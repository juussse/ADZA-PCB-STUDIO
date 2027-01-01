// SPDX-License-Identifier: MIT
#include "GcodeCorrector.h"

#include "../gcode/GcodeProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace adza::calib {

using gcode::formatNumber;

Corrections sectionCorrections(const ProjectCalibration &pc, board::MachiningSide side, int section, double wcoX,
                               double wcoY, bool wcoKnown, std::string *why)
{
    Corrections c;
    c.segmentLength = std::clamp(pc.settings.segmentLength, 0.2, 10.0);
    const SideCalibration &s = pc.side(side);
    auto fail = [&](const std::string &m) {
        if (why)
            *why = m;
        return c;
    };
    if (!pc.settings.heightMap)
        return fail("");
    std::string bad;
    if (!s.heightMap.usable(&bad, pc.allowSimulatedMaps))
        return fail(bad);
    if (s.heightMapSection != section)
        return fail(s.heightMapSection < 0
                        ? "el mapa de alturas no se midió en la colocación de la sección " + std::to_string(section + 1)
                        : "el mapa de alturas se midió en la sección " + std::to_string(s.heightMapSection + 1)
                              + ", no en la " + std::to_string(section + 1));
    if (wcoKnown && s.heightMapWcoKnown
        && (std::fabs(wcoX - s.heightMapWcoX) > 0.05 || std::fabs(wcoY - s.heightMapWcoY) > 0.05))
        return fail("el cero XY de trabajo cambió desde que se midió el mapa (¿se movió la placa?)");
    c.heightMap = &s.heightMap;
    c.description = "mapa de alturas de la seccion " + std::to_string(section + 1) + " (" + std::to_string(s.heightMap.nx)
                    + "x" + std::to_string(s.heightMap.ny) + "), referencia X" + formatNumber(s.heightMap.refX, 2) + " Y"
                    + formatNumber(s.heightMap.refY, 2);
    return c;
}

Corrections correctionsFor(const ProjectCalibration &pc, board::MachiningSide side, bool laser)
{
    Corrections c;
    const SideCalibration &s = pc.side(side);
    c.segmentLength = std::clamp(pc.settings.segmentLength, 0.2, 10.0);
    std::string d;
    // Solo un mapa medido de verdad y completo: nunca uno vacío, a medias, simulado o con datos rotos
    if (pc.settings.heightMap && s.heightMap.usable(nullptr, pc.allowSimulatedMaps)) {
        c.heightMap = &s.heightMap;
        d += "mapa de alturas " + std::to_string(s.heightMap.nx) + "x" + std::to_string(s.heightMap.ny) + ", desnivel "
             + formatNumber(s.heightMap.maxZ() - s.heightMap.minZ(), 3) + " mm, referencia X"
             + formatNumber(s.heightMap.refX, 2) + " Y" + formatNumber(s.heightMap.refY, 2);
    }
    bool shared = false;
    if (laser && s.laserEdges.measured) {
        // Láser con su propia alineación (bordes marcados con el haz)
        const Rigid2D &l = s.laserEdges.t;
        c.align = true;
        c.rigid = l;
        d += std::string(d.empty() ? "" : "; ") + "alineacion del laser (bordes inferior e izquierdo): giro "
             + formatNumber(l.angleDeg(), 4) + " grados, desplazamiento X" + formatNumber(l.tx, 3) + " Y"
             + formatNumber(l.ty, 3);
        c.description = d;
        return c;
    }
    const Rigid2D *t = alignmentFor(pc, side, &shared);
    if (t) {
        c.align = true;
        c.rigid = *t;
        d += std::string(d.empty() ? "" : "; ") + "alineacion por "
             + (pc.settings.align == AlignMethod::Fiducials ? "fiduciales" : "bordes")
             + (shared ? " (medida en la otra cara)" : "") + ": giro "
             + formatNumber(t->angleDeg(), 4) + " grados, desplazamiento X" + formatNumber(t->tx, 3) + " Y"
             + formatNumber(t->ty, 3);
    }
    c.description = d;
    return c;
}

namespace {
struct Word {
    char letter;
    std::string text;
    double value;
};

bool tokenize(const std::string &code, std::vector<Word> &out)
{
    for (size_t i = 0; i < code.size();) {
        const char ch = static_cast<char>(std::toupper(static_cast<unsigned char>(code[i])));
        if (std::isspace(static_cast<unsigned char>(ch))) {
            ++i;
            continue;
        }
        if (!std::isalpha(static_cast<unsigned char>(ch)))
            return false;
        size_t j = i + 1;
        while (j < code.size() && (std::isdigit(static_cast<unsigned char>(code[j])) || code[j] == '.' || code[j] == '-' || code[j] == '+'))
            ++j;
        const std::string num = code.substr(i + 1, j - i - 1);
        if (num.empty())
            return false;
        Word w{ch, num, 0};
        try {
            w.value = std::stod(num);
        } catch (...) {
            return false;
        }
        out.push_back(w);
        i = j;
    }
    return true;
}
} // namespace

CorrectedProgram applyCorrections(const std::string &gcode, const Corrections &c)
{
    CorrectedProgram r;
    std::ostringstream o;
    if (c.any())
        o << "(ADZA CORRECCIONES APLICADAS: " << gcode::asciiComment(c.description) << ")\n";
    else
        o << "(ADZA: sin correcciones de calibracion)\n";
    r.lineMap.push_back(0);

    std::istringstream in(gcode);
    std::string line;
    int ln = 0;
    auto put = [&](const std::string &txt) {
        o << txt << '\n';
        r.lineMap.push_back(ln);
    };
    bool kx = false, ky = false, kz = false;
    double x = 0, y = 0, z = 0;
    int motion = 0;
    int plane = 17;              // G17 / G18 / G19 (modal)
    bool incremental = false;    // G91 activo: no se corrige nada hasta G90
    bool any = false, bad = false;
    auto real = [&](double px, double py) {
        return c.align ? c.rigid.apply({px, py}) : geo::Point(px, py);
    };
    auto dz = [&](const geo::Point &p) {
        if (!c.heightMap)
            return 0.0;
        const double d = c.heightMap->correction(p.x, p.y);
        if (!std::isfinite(d)) {
            bad = true;
            return 0.0;
        }
        if (!any)
            r.minDz = r.maxDz = d, any = true;
        r.minDz = std::min(r.minDz, d);
        r.maxDz = std::max(r.maxDz, d);
        return d;
    };
    while (std::getline(in, line)) {
        ++ln;
        ++r.linesIn;
        std::string t = line;
        while (!t.empty() && (t.back() == '\r' || std::isspace(static_cast<unsigned char>(t.back()))))
            t.pop_back();
        const size_t first = t.find_first_not_of(" \t");
        if (first == std::string::npos || t[first] == '(' || t[first] == ';' || t[first] == '%') {
            put(t);
            continue;
        }
        std::string code = t, comment;
        const size_t pc = t.find('(');
        if (pc != std::string::npos) {
            code = t.substr(0, pc);
            comment = t.substr(pc);
        }
        if (const size_t sc = code.find(';'); sc != std::string::npos) {
            comment += (comment.empty() ? "" : " ") + std::string("(") + gcode::asciiComment(code.substr(sc + 1)) + ")";
            code = code.substr(0, sc);
        }
        std::vector<Word> words;
        if (!tokenize(code, words)) {
            r.diagnostics.push_back({Severity::Error, ln, "No se entiende la línea «" + t + "»"});
            put(t);
            continue;
        }
        bool hasX = false, hasY = false, hasZ = false;
        bool hasI = false, hasJ = false, hasK = false, hasR = false;
        double I = 0, J = 0, K = 0, R = 0;
        bool homing = false;   // G28 / G30 / G53: posición de máquina, se deja tal cual
        double nx = x, ny = y, nz = z;
        std::string gPrefix, fWord, others;
        bool unsupported = false;
        for (const auto &w : words) {
            switch (w.letter) {
            case 'G': {
                const double g = w.value;
                if (std::fabs(g) < 1e-9 || std::fabs(g - 1) < 1e-9) {
                    motion = std::fabs(g) < 1e-9 ? 0 : 1;
                } else if (std::fabs(g - 2) < 1e-9 || std::fabs(g - 3) < 1e-9) {
                    motion = std::fabs(g - 2) < 1e-9 ? 2 : 3;   // arco en XY (G17): se convierte en tramos
                } else if (std::fabs(g - 17) < 1e-9 || std::fabs(g - 18) < 1e-9 || std::fabs(g - 19) < 1e-9) {
                    plane = static_cast<int>(std::lround(g));   // plano de los arcos (los tramos salen en G1)
                    gPrefix += "G" + w.text + " ";
                } else if (std::fabs(g - 28) < 1e-9 || std::fabs(g - 30) < 1e-9 || std::fabs(g - 53) < 1e-9) {
                    homing = true;
                } else if (std::fabs(g - 91) < 1e-9) {
                    incremental = true;
                    gPrefix += "G" + w.text + " ";
                } else if (std::fabs(g - 90) < 1e-9) {
                    incremental = false;
                    gPrefix += "G" + w.text + " ";
                } else if (std::fabs(g - 40) < 1e-9 || std::fabs(g - 49) < 1e-9 || std::fabs(g - 80) < 1e-9
                           || std::fabs(g - 61) < 1e-9 || std::fabs(g - 64) < 1e-9 || std::fabs(g - 43.1) < 1e-9) {
                    gPrefix += "G" + w.text + " ";             // modales que no mueven
                } else if (std::fabs(g - 4) < 1e-9 || std::fabs(g - 21) < 1e-9 || (g >= 54 - 1e-9 && g <= 59 + 1e-9)
                           || std::fabs(g - 94) < 1e-9) {
                    gPrefix += "G" + w.text + " ";
                } else {
                    unsupported = true;
                }
                break;
            }
            case 'X': hasX = true, nx = w.value; break;
            case 'Y': hasY = true, ny = w.value; break;
            case 'Z': hasZ = true, nz = w.value; break;
            case 'F': fWord = " F" + w.text; break;
            case 'I': hasI = true, I = w.value; break;
            case 'J': hasJ = true, J = w.value; break;
            case 'K': hasK = true, K = w.value; break;
            case 'R': hasR = true, R = w.value; break;
            default: others += std::string(" ") + w.letter + w.text; break;
            }
        }
        if (homing && !unsupported) {
            // G28/G30 (ir al origen, a menudo «G28 G91 Z0») y G53 (coordenadas de máquina): tal cual;
            // después la posición de trabajo no se conoce hasta el siguiente movimiento absoluto
            put(t);
            kx = ky = kz = false;
            continue;
        }
        if (incremental && !unsupported && (hasX || hasY || hasZ)) {
            r.diagnostics.push_back({Severity::Error, ln, "Movimiento incremental (G91) en «" + t + "»: no se puede corregir"});
            put(t);
            continue;
        }
        if (unsupported) {
            r.diagnostics.push_back({Severity::Error, ln, "La línea «" + t + "» usa una orden que no se puede corregir "
                                                          "(arcos, G91, G28, G38, G92…)"});
            put(t);
            continue;
        }
        const bool arc = motion >= 2;
        if (!(hasX || hasY || hasZ) && !(arc && (hasI || hasJ || hasK || hasR))) {
            put(t);
            continue;
        }
        const bool knowXY = (kx || hasX) && (ky || hasY);
        if (!knowXY) {
            // Aún no se conoce la posición en planta (subida inicial): tal cual
            put(t);
            x = nx, y = ny, z = nz;
            kx |= hasX, ky |= hasY, kz |= hasZ;
            continue;
        }
        const bool zKnown = kz || hasZ;
        if (arc) {
            // Arco G2/G3 (G17, G18 o G19): tramos rectos que siguen la superficie (y la alineación)
            if (!kz && (hasZ || c.heightMap || plane != 17)) {   // sin la Z de partida no se sabe el arco
                r.diagnostics.push_back({Severity::Error, ln, "Arco sin altura conocida: «" + t + "»"});
                put(t);
                continue;
            }
            std::vector<cam::Point3> pts;
            const bool hasOff = plane == 18 ? (hasK || hasI) : plane == 19 ? (hasJ || hasK) : (hasI || hasJ);
            if (!hasR && !hasOff) {
                r.diagnostics.push_back({Severity::Error, ln, "Arco sin desplazamientos al centro ni R: «" + t + "»"});
                put(t);
                continue;
            }
            // Desplazamientos al centro en el orden de ejes del plano (G17: I J; G18: K I; G19: J K)
            const double offA = plane == 18 ? K : plane == 19 ? J : I;
            const double offB = plane == 18 ? I : plane == 19 ? K : J;
            if (gcode::arcPoints({x, y, z}, {nx, ny, nz}, plane, motion == 2, hasR, R, offA, offB, 0.002, pts)
                    == gcode::ArcCheck::ImpossibleRadius
                || pts.empty()) {
                r.diagnostics.push_back({Severity::Error, ln, "Arco imposible: «" + t + "»"});
                put(t);
                continue;
            }
            // Troceado extra para que ningún tramo supere la longitud de segmento del mapa
            std::vector<cam::Point3> fine;
            cam::Point3 prev{x, y, z};
            for (const auto &p : pts) {
                int n = 1;
                const double l = std::hypot(p.x - prev.x, p.y - prev.y);
                if (c.heightMap && l > c.segmentLength)
                    n = static_cast<int>(std::ceil(l / c.segmentLength - 1e-9));
                for (int k = 1; k <= n; ++k) {
                    const double f = static_cast<double>(k) / n;
                    fine.push_back({prev.x + (p.x - prev.x) * f, prev.y + (p.y - prev.y) * f, prev.z + (p.z - prev.z) * f});
                }
                prev = p;
            }
            bool firstSeg = true;
            for (const auto &p : fine) {
                const geo::Point q = real(p.x, p.y);
                std::string l = gPrefix + "G1 X" + formatNumber(q.x, 4) + " Y" + formatNumber(q.y, 4);
                if (zKnown)
                    l += " Z" + formatNumber(p.z + dz(q), 4);
                if (firstSeg) {
                    l += fWord + others;
                    if (!comment.empty())
                        l += " " + comment;
                }
                put(l);
                gPrefix.clear();
                firstSeg = false;
            }
            x = nx, y = ny, z = nz;
            kx = ky = true;
            kz |= hasZ;
            continue;
        }
        // Tramos: los de corte se trocean para seguir la superficie
        int pieces = 1;
        const double len = std::hypot(nx - x, ny - y);
        if (motion == 1 && c.heightMap && kx && ky && len > c.segmentLength)
            pieces = static_cast<int>(std::ceil(len / c.segmentLength - 1e-9));
        for (int k = 1; k <= pieces; ++k) {
            const double f = static_cast<double>(k) / pieces;
            const double px = (kx && ky) ? x + (nx - x) * f : nx, py = (kx && ky) ? y + (ny - y) * f : ny;
            const double pz = zKnown ? (kz ? z + (nz - z) * f : nz) : 0;
            const geo::Point q = real(px, py);
            std::string l = gPrefix + (motion == 0 ? "G0" : "G1") + " X" + formatNumber(q.x, 4) + " Y" + formatNumber(q.y, 4);
            if (zKnown)
                l += " Z" + formatNumber(pz + dz(q), 4);
            if (k == 1)
                l += fWord + others;
            if (k == 1 && !comment.empty())
                l += " " + comment;
            put(l);
            gPrefix.clear();
        }
        x = nx, y = ny, z = nz;
        kx = ky = true;
        kz |= hasZ;
    }
    if (bad)
        r.diagnostics.push_back({Severity::Error, 0, "El mapa de alturas da correcciones de Z no válidas: no se aplica"});
    r.text = o.str();
    r.linesOut = static_cast<int>(std::count(r.text.begin(), r.text.end(), '\n'));
    return r;
}

} // namespace adza::calib
