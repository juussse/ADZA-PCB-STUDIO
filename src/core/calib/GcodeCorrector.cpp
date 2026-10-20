// SPDX-License-Identifier: MIT
#include "GcodeCorrector.h"

#include "../gcode/GcodeProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace adza::calib {

using gcode::formatNumber;

Corrections correctionsFor(const ProjectCalibration &pc, board::MachiningSide side, bool laser)
{
    Corrections c;
    const SideCalibration &s = pc.side(side);
    c.segmentLength = std::clamp(pc.settings.segmentLength, 0.2, 10.0);
    std::string d;
    if (pc.settings.heightMap && s.heightMap.measured()) {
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

    std::istringstream in(gcode);
    std::string line;
    int ln = 0;
    bool kx = false, ky = false, kz = false;
    double x = 0, y = 0, z = 0;
    int motion = 0;
    bool any = false;
    auto real = [&](double px, double py) {
        return c.align ? c.rigid.apply({px, py}) : geo::Point(px, py);
    };
    auto dz = [&](const geo::Point &p) {
        if (!c.heightMap)
            return 0.0;
        const double d = c.heightMap->correction(p.x, p.y);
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
        if (first == std::string::npos || t[first] == '(' || t[first] == ';') {
            o << t << '\n';
            continue;
        }
        std::string code = t, comment;
        const size_t pc = t.find('(');
        if (pc != std::string::npos) {
            code = t.substr(0, pc);
            comment = t.substr(pc);
        }
        std::vector<Word> words;
        if (!tokenize(code, words)) {
            r.diagnostics.push_back({Severity::Error, ln, "No se entiende la línea «" + t + "»"});
            o << t << '\n';
            continue;
        }
        bool hasX = false, hasY = false, hasZ = false;
        double nx = x, ny = y, nz = z;
        std::string gPrefix, fWord, others;
        bool unsupported = false;
        for (const auto &w : words) {
            switch (w.letter) {
            case 'G': {
                const double g = w.value;
                if (std::fabs(g) < 1e-9 || std::fabs(g - 1) < 1e-9) {
                    motion = std::fabs(g) < 1e-9 ? 0 : 1;
                } else if (std::fabs(g - 4) < 1e-9 || std::fabs(g - 17) < 1e-9 || std::fabs(g - 21) < 1e-9
                           || std::fabs(g - 54) < 1e-9 || std::fabs(g - 90) < 1e-9 || std::fabs(g - 94) < 1e-9) {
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
            default: others += std::string(" ") + w.letter + w.text; break;
            }
        }
        if (unsupported) {
            r.diagnostics.push_back({Severity::Error, ln, "La línea «" + t + "» usa una orden que no se puede corregir "
                                                          "(arcos, G91, G28, G38, G92…)"});
            o << t << '\n';
            continue;
        }
        if (!(hasX || hasY || hasZ)) {
            o << t << '\n';
            continue;
        }
        const bool knowXY = (kx || hasX) && (ky || hasY);
        if (!knowXY) {
            // Aún no se conoce la posición en planta (subida inicial): tal cual
            o << t << '\n';
            x = nx, y = ny, z = nz;
            kx |= hasX, ky |= hasY, kz |= hasZ;
            continue;
        }
        const bool zKnown = kz || hasZ;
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
            o << l << '\n';
            gPrefix.clear();
        }
        x = nx, y = ny, z = nz;
        kx = ky = true;
        kz |= hasZ;
    }
    r.text = o.str();
    r.linesOut = static_cast<int>(std::count(r.text.begin(), r.text.end(), '\n'));
    return r;
}

} // namespace adza::calib
