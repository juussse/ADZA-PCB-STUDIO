// SPDX-License-Identifier: MIT
// Intérprete Gerber RS-274X / X2.
//
// Referencia: "The Gerber Layer Format Specification", Ucamco (rev. 2021+).
// Soportado: %FS (L/T, A/I), %MO, G70/G71, %AD (C, R, O, P con agujero y
// macros), %AM (primitivas 1, 2, 4, 5, 6, 7, 20, 21, 22, variables y
// expresiones), %AB (aperturas de bloque), %LP (polaridad en orden),
// %LM/%LR/%LS, %SR, %TF, D01/D02/D03 con coordenadas modales, G01/G02/G03,
// G74/G75, G36/G37, G90/G91, G04, G54/G55, M00/M01/M02.
// Obsoletos no aplicados (se informan): IP NEG, IR, MI, OF, SF, AS.

#include "GerberLayer.h"

#include "ApertureMacro.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <set>

namespace adza::gerber {

std::string GerberLayer::fileAttribute(const std::string &key, size_t index) const
{
    auto it = fileAttributes.find(key);
    if (it == fileAttributes.end() || index >= it->second.size())
        return {};
    return it->second[index];
}

bool looksLikeGerber(const std::string &c)
{
    const std::string head = c.substr(0, 4096);
    return head.find("%FS") != std::string::npos || head.find("%MO") != std::string::npos
        || head.find("%ADD") != std::string::npos
        || (head.find("G04") != std::string::npos && head.find("M48") == std::string::npos);
}

namespace {

constexpr double kInch = 25.4;

/// Bloque: o una palabra normal, o un comando extendido (%...%) con varias palabras.
struct Block {
    bool extended = false;
    std::vector<std::string> words;
    int line = 0;
};

std::vector<Block> tokenize(const std::string &s, Diagnostics &diag)
{
    std::vector<Block> out;
    int line = 1;
    size_t i = 0;
    const size_t n = s.size();
    std::string cur;
    int curLine = 1;
    while (i < n) {
        char ch = s[i];
        if (ch == '\n') {
            ++line;
            ++i;
            continue;
        }
        if (ch == '\r') {
            ++i;
            continue;
        }
        if (ch == '%') {
            // Comando extendido: hasta el siguiente '%'
            Block b;
            b.extended = true;
            b.line = line;
            ++i;
            std::string w;
            bool closed = false;
            while (i < n) {
                char c = s[i];
                if (c == '%') {
                    closed = true;
                    ++i;
                    break;
                }
                if (c == '\n') {
                    ++line;
                } else if (c == '\r') {
                    // ignorar
                } else if (c == '*') {
                    b.words.push_back(w);
                    w.clear();
                } else {
                    w += c;
                }
                ++i;
            }
            if (!w.empty() && w.find_first_not_of(" \t") != std::string::npos)
                b.words.push_back(w);
            if (!closed)
                diag.push_back({Severity::Error, b.line, "Comando extendido sin '%' de cierre"});
            if (!b.words.empty())
                out.push_back(std::move(b));
            continue;
        }
        if (cur.empty()) {
            if (ch == ' ' || ch == '\t') {
                ++i;
                continue;
            }
            curLine = line;
        }
        if (ch == '*') {
            Block b;
            b.words.push_back(cur);
            b.line = curLine;
            out.push_back(std::move(b));
            cur.clear();
        } else {
            cur += ch;
        }
        ++i;
    }
    if (!cur.empty() && cur.find_first_not_of(" \t") != std::string::npos)
        diag.push_back({Severity::Warning, curLine, "Texto final sin '*' de cierre: '" + cur + "'"});
    return out;
}

struct GraphicObject {
    bool dark = true;
    geo::Paths shape;
};

struct Aperture {
    enum class Kind { Circle, Rect, Obround, Polygon, Macro, Block };
    Kind kind = Kind::Circle;
    double circleDiameter = 0;       ///< mm (solo Circle)
    geo::Paths shape;                ///< mm, centrada en el origen (sin LM/LR/LS)
    std::vector<GraphicObject> blockObjects;
    std::vector<Stroke> blockStrokes;
    bool convex = true;
};

enum class Interp { Linear, CW, CCW };
enum class Quadrant { Unset, Single, Multi };

class Parser {
public:
    Parser(GerberLayer &layer, const ParseOptions &options) : L(layer), opt(options) {}

    void run(const std::string &content)
    {
        auto blocks = tokenize(content, L.diagnostics);
        contexts.emplace_back();
        for (const auto &b : blocks) {
            if (ended)
                break;
            if (b.extended)
                extended(b);
            else
                normal(b.words[0], b.line);
        }
        flushChain();
        if (regionMode)
            diag(Severity::Error, lastLine, "Fin de archivo dentro de una región (falta G37)");
        if (srActive)
            closeStepRepeat(lastLine);
        if (contexts.size() > 1)
            diag(Severity::Error, lastLine, "Apertura de bloque %AB sin cerrar");
        if (!ended)
            diag(Severity::Warning, lastLine, "El archivo no termina con M02");
        if (arcMismatchCount > 0) {
            char buf[64];
            std::snprintf(buf, sizeof buf, "%.4f", arcMismatchMax);
            diag(Severity::Warning, arcMismatchFirstLine,
                 std::to_string(arcMismatchCount)
                     + " arco(s) con radios de inicio y fin distintos (diferencia máxima " + buf
                     + " mm); se interpola el radio a lo largo del arco");
        }
        resolve();
    }

private:
    GerberLayer &L;
    ParseOptions opt;

    // --- Estado gráfico ----------------------------------------------------
    double unitFactor = 1.0;   // unidades del archivo → mm
    bool unitsSet = false;
    std::map<int, Aperture> apertures;
    std::map<std::string, ApertureMacro> macros;
    int currentAperture = -1;
    bool dark = true;
    Interp interp = Interp::Linear;
    bool interpSet = false;
    Quadrant quadrant = Quadrant::Unset;
    geo::Point cur{0, 0};
    double rawX = 0, rawY = 0;   // valores modales en unidades del archivo
    int lastOp = 0;
    bool regionMode = false;
    bool ended = false;
    int lastLine = 0;

    // Transformaciones de objeto (LM/LR/LS)
    bool mirrorX = false, mirrorY = false;
    double rotationDeg = 0;
    double scale = 1.0;

    // Contextos de salida (pila para %AB)
    struct Context {
        std::vector<GraphicObject> objects;
        std::vector<Stroke> strokes;
        int blockCode = -1;
    };
    std::vector<Context> contexts;

    // Cadena de trazos en curso
    struct Chain {
        bool active = false;
        geo::Path pts;
        int aperture = -1;
        bool dark = true;
        double width = 0;
        bool circular = true;
    } chain;

    // Región en curso
    geo::Paths regionContours;
    geo::Path regionCurrent;

    // Step & repeat
    bool srActive = false;
    int srX = 1, srY = 1;
    double srI = 0, srJ = 0;
    size_t srObjStart = 0, srStrokeStart = 0;

    std::set<std::string> warnedOnce;

    int arcMismatchCount = 0;
    int arcMismatchFirstLine = 0;
    double arcMismatchMax = 0;

    Context &ctx() { return contexts.back(); }

    void diag(Severity s, int line, const std::string &m) { L.diagnostics.push_back({s, line, m}); }
    void warnOnce(const std::string &key, int line, const std::string &m)
    {
        if (warnedOnce.insert(key).second)
            diag(Severity::Warning, line, m);
    }

    // ---------------------------------------------------------------------
    // Coordenadas
    // ---------------------------------------------------------------------
    /// Convierte un número de coordenada del archivo a unidades del archivo.
    bool parseCoord(const std::string &txt, bool isX, double &out, int line)
    {
        if (txt.empty())
            return false;
        if (txt.find('.') != std::string::npos) {
            out = std::strtod(txt.c_str(), nullptr);
            warnOnce("decimalpoint", line,
                     "Coordenadas con punto decimal explícito (no estándar); se interpretan tal cual");
            return true;
        }
        if (!L.formatSpecified) {
            warnOnce("nofs", line,
                     "Coordenadas antes de %FS: se asume formato 2.6 con omisión de ceros a la izquierda");
            L.formatSpecified = true;
            L.xInteger = L.yInteger = 2;
            L.xDecimal = L.yDecimal = 6;
        }
        bool neg = false;
        std::string digits = txt;
        if (digits[0] == '+' || digits[0] == '-') {
            neg = digits[0] == '-';
            digits = digits.substr(1);
        }
        for (char c : digits)
            if (!std::isdigit(static_cast<unsigned char>(c)))
                return false;
        const int intD = isX ? L.xInteger : L.yInteger;
        const int decD = isX ? L.xDecimal : L.yDecimal;
        if (L.zeroOmission == ZeroOmission::Trailing) {
            // Se omitieron ceros finales: completar por la derecha.
            const size_t total = static_cast<size_t>(intD + decD);
            if (digits.size() < total)
                digits.append(total - digits.size(), '0');
        }
        double v = std::strtod(digits.c_str(), nullptr) / std::pow(10.0, decD);
        out = neg ? -v : v;
        return true;
    }

    // ---------------------------------------------------------------------
    // Comandos extendidos
    // ---------------------------------------------------------------------
    void extended(const Block &b)
    {
        lastLine = b.line;
        if (b.words[0].size() >= 2 && b.words[0].compare(0, 2, "AM") == 0) {
            auto m = parseApertureMacro(b.words, b.line, L.diagnostics);
            macros[m.name] = m;
            ++L.stats.macros;
            return;
        }
        // Las especificaciones antiguas permiten varios parámetros en un mismo
        // bloque (p. ej. "%FSLAX24Y24*MOIN*%"): se procesan en orden.
        for (const auto &w : b.words) {
            const auto first = w.find_first_not_of(" \t");
            if (first == std::string::npos)
                continue;
            extendedWord(w.substr(first), b);
        }
    }

    void extendedWord(const std::string &w0, const Block &b)
    {
        if (w0.size() < 2) {
            diag(Severity::Warning, b.line, "Comando extendido vacío");
            return;
        }
        const std::string cmd = w0.substr(0, 2);
        if (cmd == "FS")
            cmdFS(w0, b.line);
        else if (cmd == "MO")
            cmdMO(w0, b.line);
        else if (cmd == "AD")
            cmdAD(w0, b.line);
        else if (cmd == "AB")
            cmdAB(w0, b.line);
        else if (cmd == "LP") {
            flushChain();
            if (w0.size() > 2 && w0[2] == 'C')
                dark = false;
            else if (w0.size() > 2 && w0[2] == 'D')
                dark = true;
            else
                diag(Severity::Warning, b.line, "Polaridad %LP no reconocida: " + w0);
        } else if (cmd == "LM") {
            const std::string v = w0.substr(2);
            mirrorX = v == "X" || v == "XY";
            mirrorY = v == "Y" || v == "XY";
        } else if (cmd == "LR") {
            rotationDeg = std::strtod(w0.c_str() + 2, nullptr);
        } else if (cmd == "LS") {
            scale = std::strtod(w0.c_str() + 2, nullptr);
            if (scale <= 0) {
                diag(Severity::Warning, b.line, "Escala %LS no válida; se usa 1");
                scale = 1;
            }
        } else if (cmd == "SR")
            cmdSR(w0, b.line);
        else if (cmd == "TF") {
            auto parts = splitAttr(w0.substr(2));
            if (!parts.empty()) {
                std::string key = parts[0];
                if (!key.empty() && key[0] == '.')
                    key = key.substr(1);
                L.fileAttributes[key] = std::vector<std::string>(parts.begin() + 1, parts.end());
            }
        } else if (cmd == "TA" || cmd == "TO" || cmd == "TD") {
            // Atributos de apertura/objeto: no se usan todavía.
        } else if (cmd == "IN") {
            L.imageName = w0.substr(2);
        } else if (cmd == "LN") {
            L.layerName = w0.substr(2);
        } else if (cmd == "IP") {
            if (w0.find("NEG") != std::string::npos)
                diag(Severity::Error, b.line,
                     "Imagen negativa (%IPNEG, obsoleto) no soportada: la geometría mostrada estará invertida");
        } else if (cmd == "IR") {
            if (std::strtod(w0.c_str() + 2, nullptr) != 0.0)
                diag(Severity::Error, b.line, "Rotación de imagen %IR (obsoleto) no soportada");
        } else if (cmd == "MI") {
            if (w0.find("A1") != std::string::npos || w0.find("B1") != std::string::npos)
                diag(Severity::Error, b.line, "Espejo de imagen %MI (obsoleto) no soportado");
        } else if (cmd == "OF") {
            if (hasNonZeroAB(w0))
                diag(Severity::Error, b.line, "Desplazamiento %OF (obsoleto) no soportado");
        } else if (cmd == "SF") {
            if (w0 != "SFA1B1" && w0 != "SFA1.0B1.0")
                diag(Severity::Error, b.line, "Factor de escala %SF (obsoleto) no soportado");
        } else if (cmd == "AS") {
            if (w0 != "ASAXBY")
                diag(Severity::Error, b.line, "Selección de ejes %AS (obsoleto) no soportada");
        } else if (cmd == "IJ" || cmd == "IO" || cmd == "KO" || cmd == "PF" || cmd == "IC") {
            diag(Severity::Warning, b.line, "Comando obsoleto %" + cmd + " ignorado");
        } else {
            diag(Severity::Warning, b.line, "Comando extendido desconocido %" + w0 + " ignorado");
        }

    }

    static std::vector<std::string> splitAttr(const std::string &s)
    {
        std::vector<std::string> out;
        std::string cur;
        for (char c : s) {
            if (c == ',') {
                out.push_back(cur);
                cur.clear();
            } else {
                cur += c;
            }
        }
        out.push_back(cur);
        return out;
    }

    static bool hasNonZeroAB(const std::string &w)
    {
        for (char key : {'A', 'B'}) {
            auto p = w.find(key, 2);
            if (p != std::string::npos && std::strtod(w.c_str() + p + 1, nullptr) != 0.0)
                return true;
        }
        return false;
    }

    void cmdFS(const std::string &w, int line)
    {
        // FS[L|T|D][A|I][Nn][Gn]X<i><d>Y<i><d>[Dn][Mn]
        size_t i = 2;
        L.zeroOmission = ZeroOmission::Leading;
        L.incremental = false;
        while (i < w.size() && w[i] != 'X') {
            switch (w[i]) {
            case 'L': L.zeroOmission = ZeroOmission::Leading; break;
            case 'T':
                L.zeroOmission = ZeroOmission::Trailing;
                diag(Severity::Info, line, "Formato con omisión de ceros finales (obsoleto) aplicado");
                break;
            case 'D': L.zeroOmission = ZeroOmission::None; break;
            case 'A': L.incremental = false; break;
            case 'I':
                L.incremental = true;
                diag(Severity::Info, line, "Coordenadas incrementales (obsoleto) aplicadas");
                break;
            default: break;
            }
            ++i;
        }
        auto x = w.find('X'), y = w.find('Y');
        if (x == std::string::npos || y == std::string::npos || x + 2 >= w.size() || y + 2 >= w.size()) {
            diag(Severity::Error, line, "Formato %FS no válido: " + w);
            return;
        }
        L.xInteger = w[x + 1] - '0';
        L.xDecimal = w[x + 2] - '0';
        L.yInteger = w[y + 1] - '0';
        L.yDecimal = w[y + 2] - '0';
        if (L.xDecimal < 0 || L.xDecimal > 9 || L.yDecimal < 0 || L.yDecimal > 9) {
            diag(Severity::Error, line, "Formato %FS no válido: " + w);
            return;
        }
        L.formatSpecified = true;
    }

    void cmdMO(const std::string &w, int line)
    {
        if (w == "MOMM") {
            setUnits(Units::Millimeters);
        } else if (w == "MOIN") {
            setUnits(Units::Inches);
        } else {
            diag(Severity::Error, line, "Unidades %MO no válidas: " + w);
        }
    }

    void setUnits(Units u)
    {
        L.sourceUnits = u;
        unitFactor = u == Units::Inches ? kInch : 1.0;
        unitsSet = true;
    }

    void requireUnits(int line)
    {
        if (!unitsSet) {
            warnOnce("nounits", line, "No se declararon unidades (%MO); se asumen pulgadas según la especificación antigua");
            setUnits(Units::Inches);
        }
    }

    static std::vector<double> splitX(const std::string &s)
    {
        std::vector<double> out;
        std::string cur;
        for (char c : s) {
            if (c == 'X') {
                out.push_back(std::strtod(cur.c_str(), nullptr));
                cur.clear();
            } else {
                cur += c;
            }
        }
        if (!cur.empty())
            out.push_back(std::strtod(cur.c_str(), nullptr));
        return out;
    }

    void cmdAD(const std::string &w, int line)
    {
        requireUnits(line);
        // ADD<n><plantilla>[,<p1>X<p2>...]
        if (w.size() < 4 || w[2] != 'D') {
            diag(Severity::Error, line, "Definición de apertura no válida: " + w);
            return;
        }
        size_t i = 3;
        while (i < w.size() && std::isdigit(static_cast<unsigned char>(w[i])))
            ++i;
        const int code = std::atoi(w.substr(3, i - 3).c_str());
        if (code < 10)
            diag(Severity::Warning, line, "Código de apertura D" + std::to_string(code) + " < 10 (reservado)");
        auto comma = w.find(',', i);
        std::string tmpl = w.substr(i, comma == std::string::npos ? std::string::npos : comma - i);
        std::vector<double> p = comma == std::string::npos ? std::vector<double>{} : splitX(w.substr(comma + 1));
        auto P = [&](size_t k) { return k < p.size() ? p[k] : 0.0; };
        const double f = unitFactor;
        const double tol = opt.arcTolerance;

        Aperture a;
        geo::Paths hole;
        auto makeHole = [&](size_t idx) {
            if (p.size() > idx && P(idx) > 0)
                hole = {geo::circle({0, 0}, P(idx) * f / 2, tol)};
        };
        if (tmpl == "C") {
            a.kind = Aperture::Kind::Circle;
            a.circleDiameter = P(0) * f;
            if (p.empty())
                diag(Severity::Error, line, "Apertura circular D" + std::to_string(code) + " sin diámetro");
            if (a.circleDiameter > 0)
                a.shape = {geo::circle({0, 0}, a.circleDiameter / 2, tol)};
            makeHole(1);
        } else if (tmpl == "R") {
            a.kind = Aperture::Kind::Rect;
            a.shape = {geo::rectangle({0, 0}, P(0) * f, P(1) * f)};
            makeHole(2);
        } else if (tmpl == "O") {
            a.kind = Aperture::Kind::Obround;
            a.shape = {geo::obround({0, 0}, P(0) * f, P(1) * f, tol)};
            makeHole(2);
        } else if (tmpl == "P") {
            a.kind = Aperture::Kind::Polygon;
            const int n = static_cast<int>(P(1));
            if (n < 3 || n > 12)
                diag(Severity::Warning, line, "Apertura poligonal con " + std::to_string(n) + " vértices");
            a.shape = {geo::regularPolygon({0, 0}, P(0) * f, n, P(2))};
            makeHole(3);
        } else {
            auto it = macros.find(tmpl);
            if (it == macros.end()) {
                diag(Severity::Error, line, "Apertura D" + std::to_string(code) + " usa la macro no definida '" + tmpl + "'");
                return;
            }
            a.kind = Aperture::Kind::Macro;
            a.convex = false;
            // La macro se evalúa en unidades del archivo y luego se escala a mm.
            geo::Paths s = evaluateApertureMacro(it->second, p, tol / f, L.diagnostics, line);
            a.shape = geo::Transform2D::scaling(f).apply(s);
        }
        if (!hole.empty()) {
            a.shape = geo::subtract(a.shape, hole);
            a.convex = false;
        }
        if (a.kind == Aperture::Kind::Obround || a.kind == Aperture::Kind::Polygon
            || a.kind == Aperture::Kind::Rect || a.kind == Aperture::Kind::Circle) {
            // convexas salvo agujero (ya tratado)
        }
        apertures[code] = std::move(a);
        ++L.stats.apertures;
    }

    void cmdAB(const std::string &w, int line)
    {
        flushChain();
        if (w.size() > 2 && w[2] == 'D') {
            Context c;
            c.blockCode = std::atoi(w.c_str() + 3);
            contexts.push_back(std::move(c));
        } else {
            if (contexts.size() <= 1) {
                diag(Severity::Error, line, "%AB de cierre sin bloque abierto");
                return;
            }
            Context c = std::move(contexts.back());
            contexts.pop_back();
            Aperture a;
            a.kind = Aperture::Kind::Block;
            a.convex = false;
            a.blockObjects = std::move(c.objects);
            a.blockStrokes = std::move(c.strokes);
            apertures[c.blockCode] = std::move(a);
            ++L.stats.apertures;
        }
    }

    void cmdSR(const std::string &w, int line)
    {
        flushChain();
        if (srActive)
            closeStepRepeat(line);
        auto get = [&](char key, double def) {
            auto p = w.find(key, 2);
            return p == std::string::npos ? def : std::strtod(w.c_str() + p + 1, nullptr);
        };
        const int x = static_cast<int>(get('X', 1));
        const int y = static_cast<int>(get('Y', 1));
        if (x <= 1 && y <= 1 && w.find('I') == std::string::npos)
            return; // "%SR*%" o SRX1Y1: cierre / sin repetición
        requireUnits(line);
        srActive = true;
        srX = std::max(1, x);
        srY = std::max(1, y);
        srI = get('I', 0) * unitFactor;
        srJ = get('J', 0) * unitFactor;
        srObjStart = ctx().objects.size();
        srStrokeStart = ctx().strokes.size();
    }

    void closeStepRepeat(int line)
    {
        (void)line;
        flushChain();
        srActive = false;
        auto &objs = ctx().objects;
        auto &strokes = ctx().strokes;
        const size_t oEnd = objs.size(), sEnd = strokes.size();
        for (int ix = 0; ix < srX; ++ix) {
            for (int iy = 0; iy < srY; ++iy) {
                if (ix == 0 && iy == 0)
                    continue;
                auto t = geo::Transform2D::translation(ix * srI, iy * srJ);
                for (size_t k = srObjStart; k < oEnd; ++k)
                    objs.push_back({objs[k].dark, t.apply(objs[k].shape)});
                for (size_t k = srStrokeStart; k < sEnd; ++k)
                    strokes.push_back({t.apply(strokes[k].points), strokes[k].width});
                ++L.stats.stepRepeatCopies;
            }
        }
    }

    // ---------------------------------------------------------------------
    // Palabras normales
    // ---------------------------------------------------------------------
    void normal(const std::string &w, int line)
    {
        lastLine = line;
        if (w.empty())
            return;
        size_t i = 0;
        bool hasX = false, hasY = false, hasI = false, hasJ = false;
        double x = 0, y = 0, iv = 0, jv = 0;
        int op = 0;
        auto readInt = [&](size_t &k) {
            size_t s = k;
            while (k < w.size() && std::isdigit(static_cast<unsigned char>(w[k])))
                ++k;
            return s == k ? -1 : std::atoi(w.substr(s, k - s).c_str());
        };
        auto readNum = [&](size_t &k) {
            size_t s = k;
            if (k < w.size() && (w[k] == '+' || w[k] == '-'))
                ++k;
            while (k < w.size() && (std::isdigit(static_cast<unsigned char>(w[k])) || w[k] == '.'))
                ++k;
            return w.substr(s, k - s);
        };

        while (i < w.size()) {
            const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(w[i])));
            ++i;
            if (c == ' ' || c == '\t')
                continue;
            if (c == 'G') {
                int g = readInt(i);
                if (g == 4)
                    return; // comentario: resto de la palabra ignorado
                if (!gcode(g, line))
                    return;
            } else if (c == 'D') {
                int d = readInt(i);
                if (d < 0) {
                    diag(Severity::Warning, line, "Código D no válido en '" + w + "'");
                    return;
                }
                if (d >= 10) {
                    flushChain();
                    if (!apertures.count(d))
                        diag(Severity::Error, line, "Selección de apertura no definida D" + std::to_string(d));
                    currentAperture = d;
                } else {
                    op = d;
                }
            } else if (c == 'M') {
                int m = readInt(i);
                if (m == 2 || m == 0 || m == 1) {
                    if (m == 2 || m == 0) {
                        ended = true;
                        return;
                    }
                } else {
                    diag(Severity::Warning, line, "Código M" + std::to_string(m) + " ignorado");
                }
            } else if (c == 'X' || c == 'Y' || c == 'I' || c == 'J') {
                std::string num = readNum(i);
                double v = 0;
                if (!parseCoord(num, c == 'X' || c == 'I', v, line)) {
                    diag(Severity::Error, line, "Coordenada no válida en '" + w + "'");
                    return;
                }
                switch (c) {
                case 'X': x = v; hasX = true; break;
                case 'Y': y = v; hasY = true; break;
                case 'I': iv = v; hasI = true; break;
                default: jv = v; hasJ = true; break;
                }
            } else if (c == 'N') {
                readInt(i); // número de secuencia (obsoleto)
            } else {
                warnOnce(std::string("unk") + c, line,
                         std::string("Carácter inesperado '") + c + "' en '" + w + "' (ignorado)");
                return;
            }
        }

        const bool anyCoord = hasX || hasY || hasI || hasJ;
        if (!op && anyCoord) {
            if (lastOp) {
                op = lastOp;
                warnOnce("modalop", line, "Coordenadas sin código D (uso obsoleto): se repite la última operación");
            } else {
                diag(Severity::Warning, line, "Coordenadas sin operación D: '" + w + "'");
                return;
            }
        }
        if (!op)
            return;
        lastOp = op;
        requireUnits(line);

        // Coordenadas modales (en unidades del archivo)
        if (L.incremental) {
            if (hasX)
                rawX += x;
            if (hasY)
                rawY += y;
        } else {
            if (hasX)
                rawX = x;
            if (hasY)
                rawY = y;
        }
        geo::Point target(rawX * unitFactor, rawY * unitFactor);
        const double I = iv * unitFactor, J = jv * unitFactor;
        (void)hasI;
        (void)hasJ;

        switch (op) {
        case 1: doD01(target, I, J, line); break;
        case 2: doD02(target, line); break;
        case 3: doD03(target, line); break;
        default:
            diag(Severity::Warning, line, "Operación D0" + std::to_string(op) + " desconocida");
            break;
        }
        cur = target;
    }

    bool gcode(int g, int line)
    {
        switch (g) {
        case 1: interp = Interp::Linear; interpSet = true; break;
        case 2: interp = Interp::CW; interpSet = true; break;
        case 3: interp = Interp::CCW; interpSet = true; break;
        case 74: quadrant = Quadrant::Single; break;
        case 75: quadrant = Quadrant::Multi; break;
        case 36:
            flushChain();
            if (regionMode)
                diag(Severity::Error, line, "G36 dentro de una región");
            regionMode = true;
            regionContours.clear();
            regionCurrent.clear();
            break;
        case 37:
            if (!regionMode) {
                diag(Severity::Warning, line, "G37 sin G36 previo");
                break;
            }
            closeRegionContour();
            regionMode = false;
            if (!regionContours.empty()) {
                addObject(geo::unite(regionContours));
                ++L.stats.regions;
            }
            regionContours.clear();
            break;
        case 54: case 55: break;                      // obsoletos, sin efecto
        case 70: setUnits(Units::Inches); break;      // obsoleto
        case 71: setUnits(Units::Millimeters); break; // obsoleto
        case 90: L.incremental = false; break;
        case 91: L.incremental = true; break;
        case -1:
            diag(Severity::Warning, line, "Código G sin número");
            return false;
        default:
            diag(Severity::Warning, line, "Código G" + std::to_string(g) + " no soportado (ignorado)");
            break;
        }
        return true;
    }

    // ---------------------------------------------------------------------
    // Operaciones
    // ---------------------------------------------------------------------
    /// Puntos del arco desde `cur` hasta `end` (sin el punto inicial).
    bool arcPath(const geo::Point &end, double I, double J, int line, geo::Path &out)
    {
        if (quadrant == Quadrant::Unset) {
            warnOnce("noquad", line, "Arco sin G74/G75: se asume modo de un cuadrante (especificación antigua)");
            quadrant = Quadrant::Single;
        }
        const bool ccw = interp == Interp::CCW;
        geo::Point c;
        double sweep = 0;
        auto sweepFor = [&](const geo::Point &cc, bool full) {
            double a0 = std::atan2(cur.y - cc.y, cur.x - cc.x);
            double a1 = std::atan2(end.y - cc.y, end.x - cc.x);
            double s = a1 - a0;
            if (ccw) {
                while (s <= 0)
                    s += 2 * geo::kPi;
                if (!full && s > 2 * geo::kPi - 1e-12)
                    s = 0;
            } else {
                while (s >= 0)
                    s -= 2 * geo::kPi;
                if (!full && s < -2 * geo::kPi + 1e-12)
                    s = 0;
            }
            return s;
        };
        const bool samePoint = std::hypot(end.x - cur.x, end.y - cur.y) < 1e-9;
        if (quadrant == Quadrant::Multi) {
            c = geo::Point(cur.x + I, cur.y + J);
            sweep = samePoint ? (ccw ? 2 * geo::kPi : -2 * geo::kPi) : sweepFor(c, true);
        } else {
            // Un cuadrante: I, J sin signo; elegir el centro coherente.
            double best = 1e300;
            bool found = false;
            for (int sx : {1, -1})
                for (int sy : {1, -1}) {
                    geo::Point cc(cur.x + sx * std::fabs(I), cur.y + sy * std::fabs(J));
                    double s = sweepFor(cc, false);
                    if (std::fabs(s) > geo::kPi / 2 + 1e-6)
                        continue;
                    double r0 = std::hypot(cur.x - cc.x, cur.y - cc.y);
                    double r1 = std::hypot(end.x - cc.x, end.y - cc.y);
                    double err = std::fabs(r0 - r1);
                    if (err < best) {
                        best = err;
                        c = cc;
                        sweep = s;
                        found = true;
                    }
                }
            if (!found) {
                diag(Severity::Error, line, "Arco de un cuadrante sin centro válido; se dibuja como línea");
                out.push_back(end);
                return false;
            }
            if (samePoint)
                sweep = 0;
        }
        const double r0 = std::hypot(cur.x - c.x, cur.y - c.y);
        const double r1 = std::hypot(end.x - c.x, end.y - c.y);
        const double dr = std::fabs(r0 - r1);
        if (dr > std::max(0.005, 1e-3 * r0)) {
            if (arcMismatchCount++ == 0)
                arcMismatchFirstLine = line;
            arcMismatchMax = std::max(arcMismatchMax, dr);
        }
        if (r0 < 1e-12 || sweep == 0) {
            out.push_back(end);
            return true;
        }
        const double a0 = std::atan2(cur.y - c.y, cur.x - c.x);
        const int n = std::max(2, geo::arcSegments(std::max(r0, r1), sweep, opt.arcTolerance));
        for (int k = 1; k <= n; ++k) {
            const double t = static_cast<double>(k) / n;
            const double r = r0 + (r1 - r0) * t;
            const double ang = a0 + sweep * t;
            out.emplace_back(c.x + r * std::cos(ang), c.y + r * std::sin(ang));
        }
        out.back() = end; // exacto
        ++L.stats.arcDraws;
        return true;
    }

    void doD01(const geo::Point &end, double I, double J, int line)
    {
        if (!interpSet && warnedOnce.insert("nointerp").second)
            diag(Severity::Info, line, "D01 sin modo de interpolación previo; se asume G01 (habitual en archivos antiguos)");
        geo::Path seg;
        if (interp == Interp::Linear) {
            seg.push_back(end);
            ++L.stats.linearDraws;
        } else {
            arcPath(end, I, J, line, seg);
        }

        if (regionMode) {
            if (regionCurrent.empty())
                regionCurrent.push_back(cur);
            regionCurrent.insert(regionCurrent.end(), seg.begin(), seg.end());
            return;
        }

        auto it = apertures.find(currentAperture);
        if (it == apertures.end()) {
            diag(Severity::Error, line, "D01 sin apertura seleccionada");
            return;
        }
        const Aperture &ap = it->second;
        const bool circular = ap.kind == Aperture::Kind::Circle && ap.shape.size() <= 1;
        double width = 0;
        if (ap.kind == Aperture::Kind::Circle)
            width = ap.circleDiameter * scale;
        else {
            auto bb = geo::bounds(ap.shape);
            width = std::min(bb.width(), bb.height()) * scale;
        }

        if (!circular) {
            if (ap.kind != Aperture::Kind::Rect)
                warnOnce("drawshape", line,
                         "Trazo con apertura no circular ni rectangular (obsoleto): se aproxima con su envolvente convexa");
            if (interp != Interp::Linear && ap.kind != Aperture::Kind::Circle)
                warnOnce("arcrect", line, "Arco trazado con apertura no circular (no permitido por la especificación)");
            // Envolvente convexa de la apertura en cada segmento
            geo::Paths shape = objectTransform(geo::Point(0, 0)).apply(ap.shape);
            geo::Point prev = cur;
            for (const auto &p : seg) {
                std::vector<geo::Point> pts;
                for (const auto &poly : shape)
                    for (const auto &q : poly) {
                        pts.emplace_back(q.x + prev.x, q.y + prev.y);
                        pts.emplace_back(q.x + p.x, q.y + p.y);
                    }
                if (pts.size() >= 3)
                    addObject({geo::convexHull(pts)});
                prev = p;
            }
        }

        // Cadena (línea central y, si es circular, el área por engrosamiento)
        if (!chain.active || chain.aperture != currentAperture || chain.dark != dark
            || chain.pts.empty() || std::hypot(chain.pts.back().x - cur.x, chain.pts.back().y - cur.y) > 1e-9) {
            flushChain();
            chain.active = true;
            chain.aperture = currentAperture;
            chain.dark = dark;
            chain.width = width;
            chain.circular = circular;
            chain.pts = {cur};
        }
        chain.pts.insert(chain.pts.end(), seg.begin(), seg.end());
    }

    void flushChain()
    {
        if (!chain.active)
            return;
        chain.active = false;
        if (chain.pts.size() < 2)
            return;
        ctx().strokes.push_back({chain.pts, chain.width});
        if (chain.circular && chain.width > 0) {
            // Un estadio por segmento: la unión posterior reproduce el trazo
            // con extremos y uniones redondos, y cada objeto es local (rápido).
            const double r = chain.width / 2;
            for (size_t k = 1; k < chain.pts.size(); ++k)
                pushObject({chain.dark, {geo::stadium(chain.pts[k - 1], chain.pts[k], r, opt.arcTolerance)}});
        }
        chain.pts.clear();
    }

    void doD02(const geo::Point &end, int line)
    {
        (void)line;
        flushChain();
        if (regionMode) {
            closeRegionContour();
            regionCurrent = {end};
        }
    }

    void closeRegionContour()
    {
        if (regionCurrent.size() >= 3)
            regionContours.push_back(regionCurrent);
        regionCurrent.clear();
    }

    geo::Transform2D objectTransform(const geo::Point &at) const
    {
        auto t = geo::Transform2D::translation(at.x, at.y) * geo::Transform2D::scaling(scale)
               * geo::Transform2D::rotation(rotationDeg * geo::kPi / 180.0);
        if (mirrorX || mirrorY)
            t = t * geo::Transform2D::scaling(mirrorX ? -1 : 1, mirrorY ? -1 : 1);
        return t;
    }

    void doD03(const geo::Point &at, int line)
    {
        flushChain();
        if (regionMode) {
            diag(Severity::Error, line, "D03 (destello) dentro de una región: no permitido");
            return;
        }
        auto it = apertures.find(currentAperture);
        if (it == apertures.end()) {
            diag(Severity::Error, line, "D03 sin apertura seleccionada");
            return;
        }
        const Aperture &ap = it->second;
        auto t = objectTransform(at);
        const bool refl = t.isReflection();
        if (ap.kind == Aperture::Kind::Block) {
            for (const auto &o : ap.blockObjects) {
                geo::Paths s = t.apply(o.shape);
                if (refl)
                    s = geo::reversed(s);
                pushObject({dark ? o.dark : !o.dark, std::move(s)});
            }
            for (const auto &s : ap.blockStrokes)
                ctx().strokes.push_back({t.apply(s.points), s.width * scale});
        } else {
            geo::Paths s = t.apply(ap.shape);
            if (refl)
                s = geo::reversed(s);
            addObject(std::move(s));
        }
        ++L.stats.flashes;
    }

    void addObject(geo::Paths shape) { pushObject({dark, std::move(shape)}); }

    void pushObject(GraphicObject o)
    {
        if (!o.dark)
            ++L.stats.clearObjects;
        ctx().objects.push_back(std::move(o));
    }

    // ---------------------------------------------------------------------
    // Resolución de polaridad: los objetos se superponen en orden.
    // ---------------------------------------------------------------------
    void resolve()
    {
        auto &objs = contexts.front().objects;
        geo::Paths acc;
        size_t i = 0;
        while (i < objs.size()) {
            const bool d = objs[i].dark;
            std::vector<geo::Paths> group;
            while (i < objs.size() && objs[i].dark == d) {
                group.push_back(std::move(objs[i].shape));
                ++i;
            }
            if (d) {
                // Cada objeto está orientado positivamente, por lo que la unión
                // conjunta equivale a superponerlos uno a uno.
                group.push_back(std::move(acc));
                acc = geo::uniteMany(std::move(group));
            } else {
                acc = geo::subtract(acc, geo::uniteMany(std::move(group)));
            }
        }
        L.darkArea = std::move(acc);
        L.strokes = std::move(contexts.front().strokes);
        L.bounds = geo::bounds(L.darkArea);
        for (const auto &s : L.strokes) {
            auto b = geo::bounds(s.points);
            if (b.valid) {
                b.minX -= s.width / 2;
                b.minY -= s.width / 2;
                b.maxX += s.width / 2;
                b.maxY += s.width / 2;
            }
            L.bounds.extend(b);
        }
    }
};

} // namespace

GerberLayer parseGerber(const std::string &content, const std::string &fileName, const ParseOptions &options)
{
    GerberLayer layer;
    layer.fileName = fileName;
    Parser p(layer, options);
    p.run(content);
    return layer;
}

} // namespace adza::gerber
