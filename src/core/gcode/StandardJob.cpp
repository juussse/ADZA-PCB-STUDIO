// SPDX-License-Identifier: MIT
#include "StandardJob.h"

#include "../machine/MachineProfile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>

namespace adza::gcode {

namespace {

/// Parte código y comentarios de una línea: devuelve las palabras (letra + número tal
/// cual) y deja los comentarios en `comments` (con sus paréntesis o su «;»).
std::vector<std::string> splitWords(const std::string &raw, std::string &comments, bool &ok)
{
    std::vector<std::string> words;
    std::string code;
    ok = true;
    for (size_t i = 0; i < raw.size(); ++i) {
        const char c = raw[i];
        if (c == '(') {
            const size_t e = raw.find(')', i);
            if (e == std::string::npos) {
                ok = false;
                return {};
            }
            comments += raw.substr(i, e - i + 1);
            i = e;
            continue;
        }
        if (c == ';') {
            comments += raw.substr(i);
            break;
        }
        if (!std::isspace(static_cast<unsigned char>(c)))
            code.push_back(c);
    }
    for (size_t i = 0; i < code.size();) {
        if (!std::isalpha(static_cast<unsigned char>(code[i]))) {
            ok = false;
            return {};
        }
        size_t j = i + 1;
        while (j < code.size() && (std::isdigit(static_cast<unsigned char>(code[j])) || code[j] == '.' || code[j] == '-' || code[j] == '+'))
            ++j;
        words.push_back(code.substr(i, j - i));
        i = j;
    }
    return words;
}

double wordValue(const std::string &w)
{
    return w.size() > 1 ? std::strtod(w.c_str() + 1, nullptr) : 0.0;
}

char letterOf(const std::string &w)
{
    return static_cast<char>(std::toupper(static_cast<unsigned char>(w[0])));
}

std::string mm(double v, int dec = 2)
{
    return formatNumber(v, dec);
}

} // namespace

ToolChangeRewrite rewriteToolChanges(const std::string &text)
{
    ToolChangeRewrite r;
    r.text.reserve(text.size() + 64);
    std::string lastTool;
    int line = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        const bool hasNl = end != std::string::npos;
        if (!hasNl)
            end = text.size();
        std::string raw = text.substr(start, end - start);
        start = hasNl ? end + 1 : end;
        ++line;
        const bool cr = !raw.empty() && raw.back() == '\r';
        if (cr)
            raw.pop_back();
        std::string comments;
        bool ok = true;
        const auto words = splitWords(raw, comments, ok);
        bool m6 = false;
        std::string tool;
        for (const auto &w : words) {
            if (letterOf(w) == 'M' && std::fabs(wordValue(w) - 6) < 1e-9)
                m6 = true;
            if (letterOf(w) == 'T')
                tool = "T" + formatNumber(wordValue(w), 0);
        }
        if (!tool.empty())
            lastTool = tool;
        std::string out = raw;
        if (ok && m6) {
            const std::string t = tool.empty() ? lastTool : tool;
            std::string code;
            for (const auto &w : words) {
                if (letterOf(w) == 'M' && std::fabs(wordValue(w) - 6) < 1e-9)
                    continue;   // GRBL no tiene M6
                code += w + " ";
            }
            code += "M5 M0 (";
            code += asciiComment("Cambio de herramienta" + (t.empty() ? std::string() : " " + t)
                                 + ": monte la herramienta y mida Z antes de seguir");
            code += ")";
            out = code + comments;
            r.lines.push_back(line);
            r.tools.push_back(t);
            ++r.count;
            r.diagnostics.push_back(
                {Severity::Warning, line,
                 "Cambio de herramienta (M6" + (t.empty() ? std::string() : " " + t)
                     + "): GRBL no lo hace solo; se convierte en una pausa M0 con el husillo parado para cambiarla a mano y medir Z"});
        }
        r.text += out;
        if (cr)
            r.text += '\r';
        if (hasNl)
            r.text += '\n';
    }
    return r;
}

Diagnostics checkAgainstStock(const Program &p, const board::WorkMaterial &mat, const machine::MachineProfile *machine)
{
    Diagnostics d;
    if (p.moves.empty()) {
        d.push_back({Severity::Warning, 0, "El programa no tiene movimientos"});
        return d;
    }
    const double eps = 1e-3;
    struct Count {
        int n = 0, line = 0;
        void hit(int l)
        {
            if (n++ == 0)
                line = l;
        }
    } outside, through, rapidIn, dry, fast, fastZ;
    double lowest = 0, fastest = 0, fastestZ = 0, maxS = 0;
    int maxSLine = 0;
    auto outXY = [&](const cam::Point3 &q) {
        return q.x < -eps || q.y < -eps || q.x > mat.width + eps || q.y > mat.height + eps;
    };
    for (const auto &m : p.moves) {
        const double zlow = std::min(m.from.z, m.to.z);
        const bool inside = zlow < -eps;   // por debajo de la superficie del material
        // Los arcos llegan divididos en tramos rectos: con los extremos basta (el material es convexo)
        if (inside && (outXY(m.from) || outXY(m.to)))
            outside.hit(m.line);
        if (zlow < -mat.thickness - eps) {
            through.hit(m.line);
            lowest = std::min(lowest, zlow);
        }
        // En rápido dentro del material: moverse en X/Y o bajar. Subir en rápido desde el
        // fondo de un corte (la retirada habitual de Fusion: «G0 Z15») no es un problema.
        if (m.kind == MoveKind::Rapid && inside) {
            const bool movesXY = std::hypot(m.to.x - m.from.x, m.to.y - m.from.y) > eps;
            const bool goesDown = m.to.z < m.from.z - eps;
            if (movesXY || goesDown)
                rapidIn.hit(m.line);
        }
        if (m.kind == MoveKind::Feed && inside && (m.spindleDir == 0 || m.spindle <= 0))
            dry.hit(m.line);
        if (m.kind == MoveKind::Feed && machine) {
            const double dxy = std::hypot(m.to.x - m.from.x, m.to.y - m.from.y);
            if (dxy < 1e-9) {
                if (m.feed > machine->maxFeedZ + eps) {
                    fastZ.hit(m.line);
                    fastestZ = std::max(fastestZ, m.feed);
                }
            } else if (m.feed > machine->maxFeedXY + eps) {
                fast.hit(m.line);
                fastest = std::max(fastest, m.feed);
            }
        }
        if (m.spindleDir == 3 && m.spindle > maxS) {
            maxS = m.spindle;
            maxSLine = m.line;
        }
    }
    auto first = [](const Count &c) {
        return " (" + std::to_string(c.n) + " movimiento(s); el primero en la línea " + std::to_string(c.line) + ")";
    };
    if (outside.n)
        d.push_back({Severity::Warning, outside.line,
                     "Corta fuera del material" + first(outside) + ": el material va de X0 a X" + mm(mat.width) + " y de Y0 a Y"
                         + mm(mat.height) + ". Compruebe el origen del programa y el tamaño del material"});
    if (through.n)
        d.push_back({Severity::Warning, through.line,
                     "Llega a Z" + mm(lowest, 3) + " y el material mide " + mm(mat.thickness)
                         + " mm de alto: lo atraviesa y puede tocar la mesa" + first(through)});
    if (rapidIn.n)
        d.push_back({Severity::Warning, rapidIn.line,
                     "Movimiento rápido (G0) por debajo de la superficie del material" + first(rapidIn)
                         + ": la herramienta chocaría con el material"});
    if (dry.n)
        d.push_back({Severity::Warning, dry.line, "Avanza dentro del material con el husillo parado" + first(dry)});
    if (machine) {
        if (fast.n)
            d.push_back({Severity::Warning, fast.line,
                         "Avance F" + mm(fastest, 0) + " por encima del máximo de la máquina en X/Y (" + mm(machine->maxFeedXY, 0)
                             + " mm/min, $110/$111): GRBL lo limitará" + first(fast)});
        if (fastZ.n)
            d.push_back({Severity::Warning, fastZ.line,
                         "Avance F" + mm(fastestZ, 0) + " por encima del máximo de la máquina en Z (" + mm(machine->maxFeedZ, 0)
                             + " mm/min, $112): GRBL lo limitará" + first(fastZ)});
        if (maxS > machine->spindleMaxRpm + eps)
            d.push_back({Severity::Warning, maxSLine,
                         "S" + mm(maxS, 0) + " por encima del máximo del husillo (" + mm(machine->spindleMaxRpm, 0)
                             + ", $30): GRBL lo limitará"});
        if (p.hasBounds) {
            const double dx = p.maxX - p.minX, dy = p.maxY - p.minY, dz = p.maxZ - p.minZ;
            if (dx > machine->travelX + eps || dy > machine->travelY + eps || dz > machine->travelZ + eps)
                d.push_back({Severity::Warning, 0,
                             "El programa ocupa " + mm(dx, 1) + " × " + mm(dy, 1) + " × " + mm(dz, 1)
                                 + " mm y el recorrido de la máquina es de " + mm(machine->travelX, 0) + " × "
                                 + mm(machine->travelY, 0) + " × " + mm(machine->travelZ, 0) + " mm: no cabe entero"});
        }
    }
    return d;
}

} // namespace adza::gcode
