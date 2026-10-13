// SPDX-License-Identifier: MIT
#include "ApertureMacro.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <sstream>

namespace adza::gerber {

namespace {

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

std::vector<std::string> splitComma(const std::string &s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == ',') {
            out.push_back(trim(cur));
            cur.clear();
        } else {
            cur += ch;
        }
    }
    out.push_back(trim(cur));
    return out;
}

/// Analizador descendente recursivo para las expresiones de macro.
class ExprParser {
public:
    ExprParser(const std::string &s, const std::map<int, double> &vars) : s_(s), vars_(vars) {}

    double parse(bool &ok)
    {
        double v = expr();
        skipWs();
        if (pos_ != s_.size())
            ok_ = false;
        ok = ok_;
        return v;
    }

private:
    void skipWs()
    {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_])))
            ++pos_;
    }
    bool peek(char c)
    {
        skipWs();
        return pos_ < s_.size() && s_[pos_] == c;
    }
    double expr()
    {
        double v = term();
        for (;;) {
            if (peek('+')) {
                ++pos_;
                v += term();
            } else if (peek('-')) {
                ++pos_;
                v -= term();
            } else {
                return v;
            }
        }
    }
    double term()
    {
        double v = factor();
        for (;;) {
            if (peek('x') || peek('X')) {
                ++pos_;
                v *= factor();
            } else if (peek('/')) {
                ++pos_;
                double d = factor();
                if (d == 0.0) {
                    ok_ = false;
                    return 0.0;
                }
                v /= d;
            } else {
                return v;
            }
        }
    }
    double factor()
    {
        skipWs();
        if (pos_ >= s_.size()) {
            ok_ = false;
            return 0.0;
        }
        char c = s_[pos_];
        if (c == '+') {
            ++pos_;
            return factor();
        }
        if (c == '-') {
            ++pos_;
            return -factor();
        }
        if (c == '(') {
            ++pos_;
            double v = expr();
            if (!peek(')')) {
                ok_ = false;
                return v;
            }
            ++pos_;
            return v;
        }
        if (c == '$') {
            ++pos_;
            size_t start = pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_])))
                ++pos_;
            if (start == pos_) {
                ok_ = false;
                return 0.0;
            }
            int idx = std::atoi(s_.substr(start, pos_ - start).c_str());
            auto it = vars_.find(idx);
            // Variable no definida: la especificación indica valor 0.
            return it == vars_.end() ? 0.0 : it->second;
        }
        if (std::isdigit(static_cast<unsigned char>(c)) || c == '.') {
            size_t start = pos_;
            while (pos_ < s_.size()
                   && (std::isdigit(static_cast<unsigned char>(s_[pos_])) || s_[pos_] == '.'))
                ++pos_;
            return std::strtod(s_.substr(start, pos_ - start).c_str(), nullptr);
        }
        ok_ = false;
        ++pos_;
        return 0.0;
    }

    const std::string &s_;
    const std::map<int, double> &vars_;
    size_t pos_ = 0;
    bool ok_ = true;
};

geo::Paths rotated(const geo::Path &p, double deg)
{
    if (deg == 0.0)
        return {p};
    return {geo::Transform2D::rotation(deg * geo::kPi / 180.0).apply(p)};
}

geo::Paths rotated(const geo::Paths &p, double deg)
{
    if (deg == 0.0)
        return p;
    return geo::Transform2D::rotation(deg * geo::kPi / 180.0).apply(p);
}

} // namespace

double evaluateMacroExpression(const std::string &expr, const std::map<int, double> &vars, bool &ok)
{
    ExprParser p(expr, vars);
    return p.parse(ok);
}

ApertureMacro parseApertureMacro(const std::vector<std::string> &words, int line, Diagnostics &diag)
{
    ApertureMacro m;
    m.line = line;
    m.name = trim(words.empty() ? std::string() : words[0].substr(2));
    for (size_t i = 1; i < words.size(); ++i) {
        std::string w = trim(words[i]);
        if (w.empty())
            continue;
        MacroStatement st;
        // Comentario: "0 texto" (el texto puede contener comas). Una primitiva
        // siempre tiene una coma justo después del código.
        if (w[0] == '0'
            && (w.size() == 1 || (w[1] != ',' && !std::isdigit(static_cast<unsigned char>(w[1]))))) {
            st.kind = MacroStatement::Kind::Comment;
        } else if (w[0] == '$') {
            auto eq = w.find('=');
            if (eq == std::string::npos) {
                diag.push_back({Severity::Warning, line,
                                "Macro " + m.name + ": sentencia no reconocida '" + w + "'"});
                continue;
            }
            st.kind = MacroStatement::Kind::Assignment;
            st.variable = std::atoi(w.substr(1, eq - 1).c_str());
            st.expression = w.substr(eq + 1);
        } else {
            auto parts = splitComma(w);
            st.kind = MacroStatement::Kind::Primitive;
            st.code = std::atoi(parts[0].c_str());
            st.args.assign(parts.begin() + 1, parts.end());
        }
        m.statements.push_back(std::move(st));
    }
    return m;
}

geo::Paths evaluateApertureMacro(const ApertureMacro &macro, const std::vector<double> &params,
                                 double tol, Diagnostics &diag, int line)
{
    std::map<int, double> vars;
    for (size_t i = 0; i < params.size(); ++i)
        vars[static_cast<int>(i) + 1] = params[i];

    geo::Paths shape;
    auto warn = [&](const std::string &msg) {
        diag.push_back({Severity::Warning, line, "Macro " + macro.name + ": " + msg});
    };

    for (const auto &st : macro.statements) {
        if (st.kind == MacroStatement::Kind::Comment)
            continue;
        if (st.kind == MacroStatement::Kind::Assignment) {
            bool ok = true;
            vars[st.variable] = evaluateMacroExpression(st.expression, vars, ok);
            if (!ok)
                warn("expresión no válida '" + st.expression + "'");
            continue;
        }
        std::vector<double> a;
        a.reserve(st.args.size());
        for (const auto &e : st.args) {
            bool ok = true;
            a.push_back(evaluateMacroExpression(e, vars, ok));
            if (!ok)
                warn("expresión no válida '" + e + "'");
        }
        auto arg = [&](size_t i) { return i < a.size() ? a[i] : 0.0; };

        geo::Paths prim;
        bool exposureOn = true;
        auto needs = [&](size_t n) {
            if (a.size() < n) {
                warn("primitiva " + std::to_string(st.code) + " con parámetros insuficientes");
                return false;
            }
            return true;
        };

        switch (st.code) {
        case 1: { // Círculo: exp, diámetro, cx, cy [, rotación]
            if (!needs(4))
                continue;
            exposureOn = arg(0) != 0.0;
            prim = rotated(geo::circle({arg(2), arg(3)}, std::fabs(arg(1)) / 2, tol), arg(4));
            break;
        }
        case 2:
        case 20: { // Línea vectorial: exp, ancho, xs, ys, xe, ye, rotación
            if (!needs(7))
                continue;
            exposureOn = arg(0) != 0.0;
            const double w = arg(1);
            geo::Point s(arg(2), arg(3)), e(arg(4), arg(5));
            const double dx = e.x - s.x, dy = e.y - s.y, len = std::hypot(dx, dy);
            if (len <= 0 || w <= 0)
                continue;
            const double nx = -dy / len * w / 2, ny = dx / len * w / 2;
            geo::Path r = {geo::Point(s.x + nx, s.y + ny), geo::Point(e.x + nx, e.y + ny),
                           geo::Point(e.x - nx, e.y - ny), geo::Point(s.x - nx, s.y - ny)};
            prim = rotated(r, arg(6));
            break;
        }
        case 21: { // Línea centrada: exp, ancho, alto, cx, cy, rotación
            if (!needs(6))
                continue;
            exposureOn = arg(0) != 0.0;
            prim = rotated(geo::rectangle({arg(3), arg(4)}, arg(1), arg(2)), arg(5));
            break;
        }
        case 22: { // Línea por esquina inferior izquierda (obsoleta)
            if (!needs(6))
                continue;
            exposureOn = arg(0) != 0.0;
            prim = rotated(geo::rectangle({arg(3) + arg(1) / 2, arg(4) + arg(2) / 2}, arg(1), arg(2)),
                           arg(5));
            break;
        }
        case 4: { // Contorno: exp, n, x0, y0, ..., xn, yn, rotación
            if (!needs(2))
                continue;
            exposureOn = arg(0) != 0.0;
            const int n = static_cast<int>(arg(1));
            const size_t need = 2 + 2 * static_cast<size_t>(n + 1) + 1;
            if (n < 1 || a.size() < need - 1) {
                warn("contorno con número de vértices incoherente");
                continue;
            }
            geo::Path p;
            for (int i = 0; i <= n; ++i)
                p.emplace_back(arg(2 + 2 * i), arg(3 + 2 * i));
            prim = rotated(p, a.size() >= need ? arg(need - 1) : 0.0);
            break;
        }
        case 5: { // Polígono: exp, n, cx, cy, diámetro, rotación
            if (!needs(5))
                continue;
            exposureOn = arg(0) != 0.0;
            const int n = static_cast<int>(arg(1));
            if (n < 3) {
                warn("polígono con menos de 3 vértices");
                continue;
            }
            prim = rotated(geo::regularPolygon({arg(2), arg(3)}, arg(4), n, 0.0), arg(5));
            break;
        }
        case 6: { // Moiré (obsoleto): cx, cy, dExt, grosor, hueco, anillos, gCruz, lCruz, rot
            if (!needs(8))
                continue;
            geo::Point c(arg(0), arg(1));
            double outer = arg(2);
            const double thick = arg(3), gap = arg(4);
            const int rings = static_cast<int>(arg(5));
            geo::Paths acc;
            for (int i = 0; i < rings && outer > 0; ++i) {
                double inner = outer - 2 * thick;
                geo::Paths ring = {geo::circle(c, outer / 2, tol)};
                if (inner > 0)
                    ring = geo::subtract(ring, {geo::circle(c, inner / 2, tol)});
                acc = geo::unite(acc, ring);
                outer = inner - 2 * gap;
            }
            acc = geo::unite(acc, {geo::rectangle(c, arg(7), arg(6)), geo::rectangle(c, arg(6), arg(7))});
            prim = rotated(acc, arg(8));
            break;
        }
        case 7: { // Térmico: cx, cy, dExt, dInt, hueco, rotación
            if (!needs(5))
                continue;
            geo::Point c(arg(0), arg(1));
            const double od = arg(2), id = arg(3), gap = arg(4);
            geo::Paths ring = {geo::circle(c, od / 2, tol)};
            if (id > 0)
                ring = geo::subtract(ring, {geo::circle(c, id / 2, tol)});
            ring = geo::subtract(ring, {geo::rectangle(c, od * 1.01, gap), geo::rectangle(c, gap, od * 1.01)});
            prim = rotated(ring, arg(5));
            break;
        }
        default:
            warn("primitiva desconocida " + std::to_string(st.code) + " (ignorada)");
            continue;
        }

        if (exposureOn)
            shape = geo::unite(shape, prim);
        else
            shape = geo::subtract(shape, prim);
    }
    return shape;
}

} // namespace adza::gerber
