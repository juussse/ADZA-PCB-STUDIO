// SPDX-License-Identifier: MIT
#include "Tabs.h"

#include "GcodeProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <sstream>

namespace adza::gcode {

namespace {

struct Line {
    std::string text;
    int motion = 0;              ///< 0, 1, 2, 3 (modal)
    bool moves = false;          ///< tiene X, Y o Z
    double ax = 0, ay = 0, az = 0, bx = 0, by = 0, bz = 0;
    bool hasF = false;
    double f = 0;
};

/// Palabras de una línea (sin comentarios), letra → valor.
std::vector<std::pair<char, double>> words(const std::string &raw)
{
    std::string s;
    int paren = 0;
    for (char c : raw) {
        if (c == ';' && paren == 0)
            break;
        if (c == '(') {
            ++paren;
            continue;
        }
        if (c == ')') {
            paren = std::max(0, paren - 1);
            continue;
        }
        if (paren == 0)
            s += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    std::vector<std::pair<char, double>> w;
    for (size_t i = 0; i < s.size();) {
        if (std::isalpha(static_cast<unsigned char>(s[i]))) {
            const char l = s[i++];
            size_t j = i;
            while (j < s.size() && (std::isdigit(static_cast<unsigned char>(s[j])) || s[j] == '.' || s[j] == '-' || s[j] == '+' || s[j] == ' '))
                ++j;
            std::string num;
            for (size_t k = i; k < j; ++k)
                if (s[k] != ' ')
                    num += s[k];
            try {
                w.push_back({l, num.empty() ? 0.0 : std::stod(num)});
            } catch (...) {
            }
            i = j;
        } else {
            ++i;
        }
    }
    return w;
}

std::string fmt(double v)
{
    return formatNumber(std::fabs(v) < 5e-5 ? 0.0 : v, 4);
}

struct PathPiece {
    size_t line;
    double ax, ay, bx, by, s0, len;
    bool linear;
};

} // namespace

TabResult addTabs(const std::string &text, const TabOptions &o)
{
    TabResult r;
    r.text = text;
    const double T = std::max(0.1, o.thickness);
    const double top = -(T - std::clamp(o.height, 0.05, T - 0.05));   // Z de la parte de arriba de la lengüeta
    const double half = std::max(0.1, o.length) / 2 + std::max(0.0, o.toolDiameter) / 2;
    const double margin = 1.0;
    const int count = std::max(1, o.count);
    // Interpretar las líneas (G90/G91, G20/G21, G0–G3)
    std::vector<Line> lines;
    {
        std::istringstream in(text);
        std::string raw;
        int motion = 0;
        bool absolute = true, mm = true;
        double x = 0, y = 0, z = 0;
        while (std::getline(in, raw)) {
            if (!raw.empty() && raw.back() == '\r')
                raw.pop_back();
            Line l;
            l.text = raw;
            bool hx = false, hy = false, hz = false;
            double nx = x, ny = y, nz = z;
            for (const auto &[c, v] : words(raw)) {
                if (c == 'G') {
                    const int g = static_cast<int>(std::lround(v * 10));
                    if (g == 0 || g == 10 || g == 20 || g == 30)
                        motion = g / 10;
                    else if (g == 900)
                        absolute = true;
                    else if (g == 910)
                        absolute = false;
                    else if (g == 200)
                        mm = false;
                    else if (g == 210)
                        mm = true;
                } else if (c == 'X') {
                    hx = true, nx = absolute ? v : x + v;
                } else if (c == 'Y') {
                    hy = true, ny = absolute ? v : y + v;
                } else if (c == 'Z') {
                    hz = true, nz = absolute ? v : z + v;
                } else if (c == 'F') {
                    l.hasF = true, l.f = v;
                }
            }
            if (!mm) {
                r.diagnostics.push_back({Severity::Warning, 0, "Lengüetas: el programa está en pulgadas (G20); no se ponen"});
                return r;
            }
            l.motion = motion;
            l.moves = hx || hy || hz;
            l.ax = x, l.ay = y, l.az = z;
            if (l.moves && !absolute && (motion == 1 || motion == 2 || motion == 3)) {
                r.diagnostics.push_back({Severity::Warning, 0, "Lengüetas: hay cortes en G91 (incrementales); no se ponen"});
                return r;
            }
            if (l.moves)
                x = nx, y = ny, z = nz;
            l.bx = x, l.by = y, l.bz = z;
            lines.push_back(std::move(l));
        }
    }
    // Contornos: recorridos de corte seguidos (bajo Z0) que bajan de la lengüeta
    std::vector<std::vector<PathPiece>> contours;
    {
        std::vector<PathPiece> cur;
        bool deep = false;
        double s = 0;
        auto flush = [&] {
            if (deep && !cur.empty())
                contours.push_back(cur);
            cur.clear();
            deep = false;
            s = 0;
        };
        for (size_t i = 0; i < lines.size(); ++i) {
            const Line &l = lines[i];
            if (!l.moves)
                continue;
            const bool cutting = l.motion != 0 && std::min(l.az, l.bz) < -0.01;
            if (!cutting) {
                if (l.motion == 0 || l.bz >= -0.01)
                    flush();
                continue;
            }
            const double len = std::hypot(l.bx - l.ax, l.by - l.ay);
            const bool below = std::min(l.az, l.bz) < top - 1e-6;
            if (below)
                deep = true;
            if (len > 1e-6 && below) {
                cur.push_back({i, l.ax, l.ay, l.bx, l.by, s, len, l.motion == 1});
                s += len;
            }
        }
        flush();
    }
    // Lengüetas: en la primera vuelta de cada contorno, repartidas, en tramos rectos sin esquinas
    for (const auto &c : contours) {
        // Primera vuelta: hasta volver al punto de partida
        size_t n = c.size();
        for (size_t k = 1; k < c.size(); ++k)
            if (std::hypot(c[k].bx - c[0].ax, c[k].by - c[0].ay) < 0.05) {
                n = k + 1;
                break;
            }
        const double P = c[n - 1].s0 + c[n - 1].len;
        std::vector<geo::Point> placed;
        for (int t = 0; t < count; ++t) {
            const double want = (t + 0.5) * P / count;
            double best = -1, bestD = 1e300;
            for (size_t k = 0; k < n; ++k) {
                const auto &pc = c[k];
                if (!pc.linear || pc.len < 2 * (half + margin))
                    continue;
                const double lo = pc.s0 + half + margin, hi = pc.s0 + pc.len - half - margin;
                const double sv = std::clamp(want, lo, hi);
                if (std::fabs(sv - want) < bestD)
                    bestD = std::fabs(sv - want), best = sv;
            }
            if (best < 0)
                continue;
            for (size_t k = 0; k < n; ++k) {
                const auto &pc = c[k];
                if (best >= pc.s0 - 1e-9 && best <= pc.s0 + pc.len + 1e-9 && pc.linear) {
                    const double u = (best - pc.s0) / pc.len;
                    const geo::Point p(pc.ax + (pc.bx - pc.ax) * u, pc.ay + (pc.by - pc.ay) * u);
                    bool dup = false;
                    for (const auto &q : placed)
                        dup = dup || std::hypot(q.x - p.x, q.y - p.y) < 2 * half;
                    if (!dup)
                        placed.push_back(p);
                    break;
                }
            }
        }
        if (static_cast<int>(placed.size()) < count)
            r.diagnostics.push_back({Severity::Warning, 0,
                                     "Lengüetas: en un contorno solo caben " + std::to_string(placed.size()) + " de "
                                         + std::to_string(count) + " (pocos tramos rectos largos)"});
        if (!placed.empty())
            ++r.contours;
        r.tabs.insert(r.tabs.end(), placed.begin(), placed.end());
    }
    if (r.tabs.empty())
        return r;   // ningún corte baja de la lengüeta: el programa, igual
    // Reescribir los tramos rectos que pasan por una lengüeta (en todas las pasadas bajo ella)
    std::ostringstream out;
    for (size_t i = 0; i < lines.size(); ++i) {
        const Line &l = lines[i];
        const double len = std::hypot(l.bx - l.ax, l.by - l.ay);
        std::vector<std::pair<double, double>> iv;
        if (l.moves && l.motion == 1 && len > 1e-6 && std::min(l.az, l.bz) < top - 1e-6) {
            const double dx = (l.bx - l.ax) / len, dy = (l.by - l.ay) / len;
            for (const auto &c : r.tabs) {
                const double along = (c.x - l.ax) * dx + (c.y - l.ay) * dy;
                const double off = std::fabs(-(c.x - l.ax) * dy + (c.y - l.ay) * dx);
                if (off > 0.05 || along < -half || along > len + half)
                    continue;
                iv.push_back({std::clamp((along - half) / len, 0.0, 1.0), std::clamp((along + half) / len, 0.0, 1.0)});
            }
        }
        if (iv.empty()) {
            out << l.text << "\n";
            continue;
        }
        std::sort(iv.begin(), iv.end());
        std::vector<std::pair<double, double>> merged;
        for (const auto &p : iv)
            if (!merged.empty() && p.first <= merged.back().second + 1e-9)
                merged.back().second = std::max(merged.back().second, p.second);
            else
                merged.push_back(p);
        auto at = [&](double u, double &x, double &y, double &z) {
            x = l.ax + (l.bx - l.ax) * u, y = l.ay + (l.by - l.ay) * u, z = l.az + (l.bz - l.az) * u;
        };
        out << "(Adza: lengüeta)\n";
        bool feedDone = false;
        auto feed = [&] {
            if (l.hasF && !feedDone) {
                feedDone = true;
                return " F" + fmt(l.f);
            }
            return std::string();
        };
        for (const auto &[u0, u1] : merged) {
            double x0, y0, z0, x1, y1, z1;
            at(u0, x0, y0, z0);
            at(u1, x1, y1, z1);
            if (u0 > 1e-9)
                out << "G1 X" << fmt(x0) << " Y" << fmt(y0) << " Z" << fmt(z0) << feed() << "\n";
            out << "G1 Z" << fmt(std::max(z0, top)) << feed() << "\n";
            out << "G1 X" << fmt(x1) << " Y" << fmt(y1) << " Z" << fmt(std::max(z1, top)) << "\n";
            if (z1 < top - 1e-9)
                out << "G1 Z" << fmt(z1) << "\n";
        }
        if (merged.back().second < 1 - 1e-9)
            out << "G1 X" << fmt(l.bx) << " Y" << fmt(l.by) << " Z" << fmt(l.bz) << feed() << "\n";
    }
    r.text = out.str();
    r.diagnostics.push_back({Severity::Info, 0,
                             std::to_string(r.tabs.size()) + " lengüetas en " + std::to_string(r.contours)
                                 + " contorno(s): quedan " + fmt(o.height) + " mm de material en " + fmt(o.length) + " mm"});
    return r;
}

} // namespace adza::gcode
