// SPDX-License-Identifier: MIT
#include "StandardJob.h"

#include "../machine/MachineProfile.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <regex>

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

tools::Tool defaultProgramTool()
{
    tools::Tool t;
    t.id = "programa-por-defecto";
    t.type = tools::ToolType::EndMill;
    t.diameter = 3.175;
    t.fluteLength = 20;
    t.name = "Fresa plana Ø3.175 (supuesta)";
    return t;
}

ProgramTools programTools(const std::string &text)
{
    ProgramTools r;
    // «(T1  D=6 CR=0 TAPER=45deg - ZMIN=-3 - flat end mill)»: número, diámetro, radio de la
    // punta, ángulo (en Fusion, el de cada lado respecto al eje) y tipo
    static const std::regex header(R"(\(\s*T(\d+)\s+D=([0-9.]+)([^)]*)\))", std::regex::icase);
    static const std::regex taper(R"(TAPER=([0-9.]+))", std::regex::icase);
    std::map<int, tools::Tool> library;
    std::vector<std::pair<int, int>> selects;   // (línea, T)
    int line = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos)
            end = text.size();
        const std::string raw = text.substr(start, end - start);
        start = end + 1;
        ++line;
        std::smatch m;
        if (std::regex_search(raw, m, header)) {
            const int n = std::atoi(m[1].str().c_str());
            const double d = std::strtod(m[2].str().c_str(), nullptr);
            std::string rest = m[3].str();
            for (auto &ch : rest)
                ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (d > 0 && !library.count(n)) {
                tools::Tool t;
                t.id = "programa-T" + std::to_string(n);
                t.diameter = d;
                t.fluteLength = std::max(10.0, 3 * d);
                std::smatch tm;
                const bool tapered = std::regex_search(rest, tm, taper) && std::strtod(tm[1].str().c_str(), nullptr) > 0;
                std::string kind;
                if (tapered || rest.find("chamfer") != std::string::npos || rest.find("engrav") != std::string::npos
                    || rest.find("spot") != std::string::npos) {
                    t.type = tools::ToolType::VBit;
                    t.angleDeg = tapered ? 2 * std::strtod(tm[1].str().c_str(), nullptr) : 90;
                    t.tipDiameter = 0.1;
                    kind = "Fresa en V " + formatNumber(t.angleDeg, 0) + "°";
                } else if (rest.find("drill") != std::string::npos && rest.find("end mill") == std::string::npos) {
                    t.type = tools::ToolType::Drill;
                    kind = "Broca";
                } else {
                    t.type = tools::ToolType::EndMill;
                    kind = rest.find("ball") != std::string::npos ? "Fresa esférica (se simula plana)" : "Fresa plana";
                }
                t.name = "T" + std::to_string(n) + " " + kind + " Ø" + formatNumber(d, 3);
                library[n] = t;
            }
        }
        // Palabras T fuera de los comentarios
        std::string code;
        bool inComment = false;
        for (char ch : raw) {
            if (ch == ';')
                break;
            if (ch == '(')
                inComment = true;
            else if (ch == ')')
                inComment = false;
            else if (!inComment && !std::isspace(static_cast<unsigned char>(ch)))
                code.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
        }
        for (size_t i = 0; i < code.size(); ++i)
            if (code[i] == 'T') {   // en G-code, la única palabra que empieza por T
                size_t j = i + 1;
                while (j < code.size() && std::isdigit(static_cast<unsigned char>(code[j])))
                    ++j;
                if (j > i + 1)
                    selects.push_back({line, std::atoi(code.substr(i + 1, j - i - 1).c_str())});
            }
    }
    const tools::Tool fallback = defaultProgramTool();
    std::vector<int> unknown;
    if (selects.empty()) {
        // Sin palabras T: la única herramienta descrita, o la supuesta
        if (library.size() == 1) {
            r.byLine.push_back({1, library.begin()->second});
        } else {
            r.byLine.push_back({1, fallback});
            r.diagnostics.push_back({Severity::Info, 0,
                                     "El programa no dice qué herramienta usa: la simulación supone una fresa plana de 3,175 mm"});
        }
    } else {
        for (const auto &[l, n] : selects) {
            auto it = library.find(n);
            if (it == library.end()) {
                tools::Tool t = fallback;
                t.name = "T" + std::to_string(n) + " (sin descripción; se supone Ø3.175)";
                r.byLine.push_back({l, t});
                if (std::find(unknown.begin(), unknown.end(), n) == unknown.end())
                    unknown.push_back(n);
            } else {
                r.byLine.push_back({l, it->second});
            }
        }
        if (r.byLine.front().first > 1)   // lo anterior a la primera T: con esa misma herramienta
            r.byLine.insert(r.byLine.begin(), {1, r.byLine.front().second});
    }
    for (int n : unknown)
        r.diagnostics.push_back({Severity::Info, 0,
                                 "T" + std::to_string(n) + " no está descrita en el programa: la simulación supone una fresa plana de 3,175 mm"});
    if (!library.empty()) {
        std::string list;
        for (const auto &[n, t] : library)
            list += (list.empty() ? "" : ", ") + t.name;
        r.diagnostics.push_back({Severity::Info, 0, "Herramientas del programa: " + list});
    }
    return r;
}

bool looksLikeLaser(const Program &p)
{
    bool cuts = false, below = false, m4 = false;
    for (const auto &m : p.moves) {
        if (m.kind == MoveKind::Rapid || m.spindleDir == 0 || m.spindle <= 0)
            continue;
        cuts = true;
        m4 = m4 || m.spindleDir == 4;
        below = below || std::min(m.from.z, m.to.z) < -1e-4;
    }
    return cuts && (m4 || !below);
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
