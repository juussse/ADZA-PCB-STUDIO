// SPDX-License-Identifier: MIT
// Intérprete Excellon (subconjunto usado por KiCad, Eagle/Fusion, Altium,
// Proteus, EasyEDA): cabecera M48, unidades METRIC/INCH (LZ/TZ), formato
// implícito o con punto decimal, herramientas T..C.., taladros, ranuras G85,
// fresado G00/G01 con M15/M16, repetición R y atributos de metalizado.
#include "DrillLayer.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <sstream>

namespace adza::excellon {

namespace {

std::string upper(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

Plating platingFromText(const std::string &u)
{
    if (u.find("NON_PLATED") != std::string::npos || u.find("NONPLATED") != std::string::npos
        || u.find("NPTH") != std::string::npos)
        return Plating::NonPlated;
    if (u.find("PLATED") != std::string::npos || u.find("PTH") != std::string::npos)
        return Plating::Plated;
    return Plating::Unknown;
}

class Parser {
public:
    explicit Parser(DrillLayer &l) : L(l) {}

    void run(const std::string &content)
    {
        std::istringstream in(content);
        std::string raw;
        int line = 0;
        bool sawM48 = false;
        while (std::getline(in, raw)) {
            ++line;
            std::string s = trim(raw);
            if (s.empty())
                continue;
            if (s[0] == ';') {
                comment(upper(s), line);
                continue;
            }
            std::string u = upper(s);
            // Quitar espacios internos
            u.erase(std::remove_if(u.begin(), u.end(), [](char c) { return c == ' ' || c == '\t'; }), u.end());
            if (u == "M48") {
                sawM48 = true;
                inHeader = true;
                continue;
            }
            if (inHeader) {
                header(u, line);
                continue;
            }
            if (ended)
                break;
            body(u, line);
        }
        if (!sawM48)
            diag(Severity::Warning, 0, "No se encontró la cabecera M48");
        if (!ended)
            diag(Severity::Info, line, "El archivo no termina con M30/M00");
        finishRoute();

        // Caja contenedora
        for (const auto &h : L.hits) {
            double r = toolRadius(h.tool);
            L.bounds.extend(geo::Point(h.position.x - r, h.position.y - r));
            L.bounds.extend(geo::Point(h.position.x + r, h.position.y + r));
        }
        for (const auto &sl : L.slotPaths) {
            double r = toolRadius(sl.tool);
            for (const auto &p : sl.path) {
                L.bounds.extend(geo::Point(p.x - r, p.y - r));
                L.bounds.extend(geo::Point(p.x + r, p.y + r));
            }
        }
    }

private:
    DrillLayer &L;
    bool inHeader = false;
    bool ended = false;
    bool formatKnown = false;
    bool zerosDeclared = false;
    int currentTool = -1;           // -1 = ninguna
    double x = 0, y = 0;            // mm
    bool incremental = false;
    Plating pendingPlating = Plating::Unknown;

    // Fresado
    enum class Mode { Drill, RouteRapid, RouteLinear } mode = Mode::Drill;
    bool toolDown = false;
    geo::Path route;

    std::set<std::string> warned;

    void diag(Severity s, int line, const std::string &m) { L.diagnostics.push_back({s, line, m}); }
    void warnOnce(const std::string &k, int line, const std::string &m)
    {
        if (warned.insert(k).second)
            diag(Severity::Warning, line, m);
    }

    double unit() const { return L.metric ? 1.0 : 25.4; }

    double toolRadius(int t) const
    {
        auto it = L.tools.find(t);
        return it == L.tools.end() ? 0.0 : it->second.diameter / 2;
    }

    void setDefaultFormat()
    {
        if (formatKnown)
            return;
        if (L.metric) {
            L.integerDigits = 3;
            L.decimalDigits = 3;
        } else {
            L.integerDigits = 2;
            L.decimalDigits = 4;
        }
    }

    void comment(const std::string &u, int line)
    {
        // KiCad: ;FILE_FORMAT=4:4   ;TYPE=PLATED / ;TYPE=NON_PLATED
        auto ff = u.find("FILE_FORMAT=");
        if (ff != std::string::npos) {
            int a = 0, b = 0;
            if (std::sscanf(u.c_str() + ff + 12, "%d:%d", &a, &b) == 2) {
                L.integerDigits = a;
                L.decimalDigits = b;
                formatKnown = true;
            }
        }
        if (u.find("TYPE=") != std::string::npos || u.find("TF.FILEFUNCTION") != std::string::npos
            || u.find("TA.APERFUNCTION") != std::string::npos) {
            Plating p = platingFromText(u);
            if (p != Plating::Unknown) {
                pendingPlating = p;
                if (u.find("TF.FILEFUNCTION") != std::string::npos)
                    L.filePlating = p;
            }
        }
        (void)line;
    }

    void header(const std::string &u, int line)
    {
        if (u == "%" || u == "M95") {
            inHeader = false;
            setDefaultFormat();
            return;
        }
        if (u.rfind("METRIC", 0) == 0 || u.rfind("INCH", 0) == 0) {
            L.metric = u[0] == 'M';
            L.unitsDeclared = true;
            if (u.find(",LZ") != std::string::npos) {
                L.leadingZerosKept = true;
                zerosDeclared = true;
            } else if (u.find(",TZ") != std::string::npos) {
                L.leadingZerosKept = false;
                zerosDeclared = true;
            }
            // Formato explícito, p. ej. METRIC,TZ,000.000
            auto lastComma = u.rfind(',');
            if (lastComma != std::string::npos) {
                std::string f = u.substr(lastComma + 1);
                auto dot = f.find('.');
                if (dot != std::string::npos && f.find_first_not_of("0.") == std::string::npos) {
                    L.integerDigits = static_cast<int>(dot);
                    L.decimalDigits = static_cast<int>(f.size() - dot - 1);
                    formatKnown = true;
                }
            }
            return;
        }
        if (u == "M71") {
            L.metric = true;
            L.unitsDeclared = true;
            return;
        }
        if (u == "M72") {
            L.metric = false;
            L.unitsDeclared = true;
            return;
        }
        if (u[0] == 'T' && u.size() > 1 && std::isdigit(static_cast<unsigned char>(u[1]))
            && u.find('C') != std::string::npos) {
            toolDefinition(u, line);
            return;
        }
        // Cabecera sin '%' de cierre: la primera instrucción de cuerpo la cierra.
        const bool bodyLike = u[0] == 'X' || u[0] == 'Y' || u[0] == 'T' || u == "M30" || u == "G05"
                           || u == "G81" || u.rfind("G00", 0) == 0 || u.rfind("G01", 0) == 0;
        if (bodyLike) {
            diag(Severity::Info, line, "Cabecera sin '%' de cierre: se da por terminada aquí");
            inHeader = false;
            setDefaultFormat();
            body(u, line);
            return;
        }
        // FMAT, VER, ICI, ATC, DETECT, OM48, G90, etc.: sin efecto aquí
        if (u.rfind("ICI", 0) == 0 && u.find("ON") != std::string::npos) {
            incremental = true;
            diag(Severity::Info, line, "Coordenadas incrementales (ICI,ON) aplicadas");
        }
    }

    void toolDefinition(const std::string &u, int line)
    {
        size_t i = 1;
        while (i < u.size() && std::isdigit(static_cast<unsigned char>(u[i])))
            ++i;
        int num = std::atoi(u.substr(1, i - 1).c_str());
        auto c = u.find('C', i);
        if (c == std::string::npos) {
            if (!inHeader) { // selección en el cuerpo
                selectTool(num, line);
                return;
            }
            diag(Severity::Warning, line, "Herramienta T" + std::to_string(num) + " sin diámetro");
            return;
        }
        double d = std::strtod(u.c_str() + c + 1, nullptr);
        DrillTool t;
        t.number = num;
        t.diameter = d * unit();
        t.plating = pendingPlating;
        if (t.diameter <= 0)
            diag(Severity::Warning, line, "Herramienta T" + std::to_string(num) + " con diámetro no válido");
        L.tools[num] = t;
    }

    void selectTool(int num, int line)
    {
        finishRoute();
        if (L.tools.count(num)) {
            currentTool = num;
        } else if (num == 0) {
            currentTool = -1; // T0 = descargar herramienta (si no se definió como herramienta)
        } else {
            currentTool = num;
            diag(Severity::Error, line, "Selección de herramienta no definida T" + std::to_string(num));
        }
    }

    bool parseNumber(const std::string &txt, double &out, int line)
    {
        if (txt.empty())
            return false;
        if (txt.find('.') != std::string::npos) {
            out = std::strtod(txt.c_str(), nullptr) * unit();
            return true;
        }
        if (!zerosDeclared)
            warnOnce("zeros", line,
                     "No se declaró LZ/TZ: se asume omisión de ceros a la izquierda (TZ). Verifique la escala.");
        setDefaultFormat();
        std::string d = txt;
        bool neg = false;
        if (d[0] == '+' || d[0] == '-') {
            neg = d[0] == '-';
            d = d.substr(1);
        }
        if (d.empty() || d.find_first_not_of("0123456789") != std::string::npos)
            return false;
        if (L.leadingZerosKept) {
            const size_t total = static_cast<size_t>(L.integerDigits + L.decimalDigits);
            if (d.size() < total)
                d.append(total - d.size(), '0');
        }
        double v = std::strtod(d.c_str(), nullptr) / std::pow(10.0, L.decimalDigits) * unit();
        out = neg ? -v : v;
        return true;
    }

    /// Lee X/Y de una cadena; devuelve false si hay un error.
    bool coords(const std::string &s, double &ox, double &oy, int line)
    {
        double nx = ox, ny = oy;
        size_t i = 0;
        while (i < s.size()) {
            char c = s[i];
            if (c == 'X' || c == 'Y') {
                size_t j = i + 1;
                while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '.'
                                        || s[j] == '-' || s[j] == '+'))
                    ++j;
                double v = 0;
                if (!parseNumber(s.substr(i + 1, j - i - 1), v, line)) {
                    diag(Severity::Error, line, "Coordenada no válida: " + s);
                    return false;
                }
                if (c == 'X')
                    nx = incremental ? ox + v : v;
                else
                    ny = incremental ? oy + v : v;
                i = j;
            } else {
                ++i;
            }
        }
        ox = nx;
        oy = ny;
        return true;
    }

    void addHit(int line)
    {
        if (currentTool < 0) {
            diag(Severity::Error, line, "Taladro sin herramienta seleccionada");
            return;
        }
        L.hits.push_back({currentTool, geo::Point(x, y)});
    }

    void finishRoute()
    {
        if (route.size() >= 2)
            L.slotPaths.push_back({currentTool, route});
        route.clear();
    }

    void body(const std::string &u, int line)
    {
        if (u == "M30" || u == "M00") {
            ended = true;
            return;
        }
        if (u == "%" || u == "M95")
            return;
        if (u[0] == 'T' && u.size() > 1 && std::isdigit(static_cast<unsigned char>(u[1]))) {
            if (u.find('C') != std::string::npos) {
                warnOnce("bodytool", line, "Definición de herramienta en el cuerpo (no estándar) aceptada");
                toolDefinition(u, line);
                size_t i = 1;
                while (i < u.size() && std::isdigit(static_cast<unsigned char>(u[i])))
                    ++i;
                selectTool(std::atoi(u.substr(1, i - 1).c_str()), line);
            } else {
                size_t i = 1;
                while (i < u.size() && std::isdigit(static_cast<unsigned char>(u[i])))
                    ++i;
                selectTool(std::atoi(u.substr(1, i - 1).c_str()), line);
            }
            return;
        }
        if (u == "M71") { L.metric = true; return; }
        if (u == "M72") { L.metric = false; return; }
        if (u == "G90") { incremental = false; return; }
        if (u == "G91") { incremental = true; return; }
        if (u == "G05" || u == "G81") {
            finishRoute();
            mode = Mode::Drill;
            return;
        }
        if (u == "M15") {
            toolDown = true;
            route = {geo::Point(x, y)};
            return;
        }
        if (u == "M16" || u == "M17") {
            toolDown = false;
            finishRoute();
            return;
        }
        if (u.rfind("G85", 0) != 0 && u.find("G85") != std::string::npos) {
            // Ranura: X..Y..G85X..Y..
            auto p = u.find("G85");
            double sx = x, sy = y;
            if (!coords(u.substr(0, p), sx, sy, line))
                return;
            double ex = sx, ey = sy;
            if (!coords(u.substr(p + 3), ex, ey, line))
                return;
            L.slotPaths.push_back({currentTool, {geo::Point(sx, sy), geo::Point(ex, ey)}});
            x = ex;
            y = ey;
            return;
        }
        if (u.rfind("G00", 0) == 0 || u.rfind("G0X", 0) == 0) {
            finishRoute();
            mode = Mode::RouteRapid;
            coords(u.substr(2), x, y, line);
            return;
        }
        if (u.rfind("G01", 0) == 0 || u.rfind("G02", 0) == 0 || u.rfind("G03", 0) == 0) {
            if (u[2] != '1')
                warnOnce("routearc", line, "Fresado en arco (G02/G03) aproximado como línea recta");
            mode = Mode::RouteLinear;
            coords(u.substr(3), x, y, line);
            if (toolDown)
                route.push_back(geo::Point(x, y));
            else
                warnOnce("routeup", line, "Movimiento G01 de fresado sin M15 (herramienta arriba)");
            return;
        }
        if (u[0] == 'R') {
            // Rn X.. Y..: repetir el último taladro n veces con el desplazamiento dado
            size_t i = 1;
            while (i < u.size() && std::isdigit(static_cast<unsigned char>(u[i])))
                ++i;
            int n = std::atoi(u.substr(1, i - 1).c_str());
            const bool savedInc = incremental;
            incremental = true;
            for (int k = 0; k < n; ++k) {
                if (!coords(u.substr(i), x, y, line))
                    break;
                addHit(line);
            }
            incremental = savedInc;
            return;
        }
        if (u[0] == 'X' || u[0] == 'Y') {
            if (!coords(u, x, y, line))
                return;
            if (mode == Mode::Drill)
                addHit(line);
            else if (mode == Mode::RouteLinear && toolDown)
                route.push_back(geo::Point(x, y));
            return;
        }
        if (u[0] == 'G' || u[0] == 'M' || u[0] == 'F' || u[0] == 'S') {
            // G93, M47, F/S fuera de definición, etc.
            warnOnce("ign" + u.substr(0, 3), line, "Instrucción '" + u + "' ignorada");
            return;
        }
        warnOnce("unk" + u.substr(0, 1), line, "Línea no reconocida: '" + u + "'");
    }
};

} // namespace

geo::Paths DrillLayer::toPolygons(double tol) const
{
    geo::Paths out;
    for (const auto &h : hits) {
        auto it = tools.find(h.tool);
        if (it == tools.end() || it->second.diameter <= 0)
            continue;
        out.push_back(geo::circle(h.position, it->second.diameter / 2, tol));
    }
    geo::Paths slotLines;
    for (const auto &s : slotPaths) {
        auto it = tools.find(s.tool);
        if (it == tools.end() || it->second.diameter <= 0)
            continue;
        auto p = geo::inflateOpenRound({s.path}, it->second.diameter / 2, tol);
        out.insert(out.end(), p.begin(), p.end());
    }
    return out;
}

bool looksLikeExcellon(const std::string &c)
{
    const std::string head = upper(c.substr(0, 4096));
    if (head.find("%FS") != std::string::npos || head.find("%MO") != std::string::npos)
        return false;
    return head.find("M48") != std::string::npos
        || (head.find("T01C") != std::string::npos || head.find("T1C") != std::string::npos);
}

DrillLayer parseExcellon(const std::string &content, const std::string &fileName)
{
    DrillLayer l;
    l.fileName = fileName;
    Parser p(l);
    p.run(content);
    return l;
}

} // namespace adza::excellon
