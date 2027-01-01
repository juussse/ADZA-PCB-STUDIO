// SPDX-License-Identifier: MIT
#include "Sections.h"
#include "ProbeRoutines.h"

#include <algorithm>
#include <map>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <sstream>

namespace adza::calib {

namespace {
constexpr double kEps = 1e-4;   // por debajo de Z0 = dentro del material

std::string fmt(double v, int dec = 1)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", dec, v);
    std::string s = b;
    for (char &c : s)
        if (c == '.')
            c = ',';
    return s;
}

std::string num(double v)
{
    return gcode::formatNumber(v, 4);
}

/// ¿Corta? Bajo Z0 (fresa, broca) o con el láser encendido en modo dinámico (M4 con S > 0) en un
/// movimiento de corte a cualquier Z (el láser corta en Z0 = foco, sin entrar en el material).
/// En un programa de láser (`laserProgram`, ver gcode::Program::laser) también con M3: hay
/// máquinas que encienden el láser con la misma orden que el husillo.
bool laserCut(const gcode::Move &m, bool laserProgram)
{
    return m.kind != gcode::MoveKind::Rapid && m.spindle > 0 && (m.spindleDir == 4 || (laserProgram && m.spindleDir == 3));
}

bool inMaterial(const gcode::Move &m, bool laserProgram = false)
{
    return std::min(m.from.z, m.to.z) < -kEps || laserCut(m, laserProgram);
}

double segDistance(double px, double py, double ax, double ay, double bx, double by)
{
    const double vx = bx - ax, vy = by - ay, L2 = vx * vx + vy * vy;
    const double t = L2 > 0 ? std::clamp(((px - ax) * vx + (py - ay) * vy) / L2, 0.0, 1.0) : 0.0;
    return std::hypot(px - (ax + vx * t), py - (ay + vy * t));
}

/// Palabras G de una línea (sin comentarios), en mayúsculas.
std::vector<double> gWords(const std::string &line)
{
    std::vector<double> out;
    int paren = 0;
    std::string s;
    for (char c : line) {
        if (c == '(')
            ++paren;
        else if (c == ')')
            paren = std::max(0, paren - 1);
        else if (c == ';')
            break;
        else if (!paren)
            s.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
    }
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] != 'G')
            continue;
        size_t j = i + 1;
        while (j < s.size() && s[j] == ' ')
            ++j;
        size_t k = j;
        while (k < s.size() && (std::isdigit(static_cast<unsigned char>(s[k])) || s[k] == '.'))
            ++k;
        if (k > j)
            out.push_back(std::atof(s.substr(j, k - j).c_str()));
    }
    return out;
}

std::vector<std::string> splitLines(const std::string &text)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : text) {
        if (c == '\n') {
            if (!cur.empty() && cur.back() == '\r')
                cur.pop_back();
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}
} // namespace

// ---------------------------------------------------------------------------
std::vector<Trajectory> splitTrajectories(const gcode::Program &p, int program, int firstId, const std::vector<ToolAt> &tools,
                                          double defaultDiameter)
{
    std::vector<Trajectory> out;
    auto toolAt = [&](int line) {
        double d = defaultDiameter;
        for (const auto &t : tools)
            if (t.line <= line)
                d = t.diameter;
        return d;
    };
    const auto &mv = p.moves;
    for (size_t i = 0; i < mv.size();) {
        if (!inMaterial(mv[i], p.laser)) {
            ++i;
            continue;
        }
        size_t j = i;
        while (j + 1 < mv.size() && inMaterial(mv[j + 1], p.laser))
            ++j;
        Trajectory t;
        t.id = firstId + static_cast<int>(out.size());
        t.program = program;
        t.firstMove = i, t.lastMove = j;
        t.firstLine = mv[i].line, t.lastLine = mv[j].line;
        t.toolDiameter = toolAt(mv[i].line);
        t.startX = mv[i].from.x, t.startY = mv[i].from.y;
        t.spindle = mv[i].spindle, t.spindleDir = mv[i].spindleDir;
        t.laser = p.laser || mv[i].spindleDir == 4;
        for (size_t k = i; k <= j; ++k) {
            if (t.feed <= 0 && mv[k].kind != gcode::MoveKind::Rapid)
                t.feed = mv[k].feed;
            t.bounds.extend(geo::Point(mv[k].from.x, mv[k].from.y));
            t.bounds.extend(geo::Point(mv[k].to.x, mv[k].to.y));
        }
        const double r = t.toolDiameter / 2;
        t.bounds.minX -= r, t.bounds.minY -= r, t.bounds.maxX += r, t.bounds.maxY += r;
        out.push_back(t);
        i = j + 1;
    }
    return out;
}

bool destroysFiducial(const Trajectory &t, const gcode::Program &p, const std::vector<geo::Point> &fiducials,
                      double fiducialDiameter, double margin)
{
    const double reach = fiducialDiameter / 2 + t.toolDiameter / 2 + margin;
    for (const auto &f : fiducials) {
        if (f.x < t.bounds.minX - reach || f.x > t.bounds.maxX + reach || f.y < t.bounds.minY - reach
            || f.y > t.bounds.maxY + reach)
            continue;
        for (size_t k = t.firstMove; k <= t.lastMove && k < p.moves.size(); ++k) {
            const auto &m = p.moves[k];
            if (inMaterial(m, p.laser) && segDistance(f.x, f.y, m.from.x, m.from.y, m.to.x, m.to.y) < reach)
                return true;
        }
    }
    return false;
}

namespace {
cam::Point3 lerp3(const cam::Point3 &a, const cam::Point3 &b, double t)
{
    return {a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t};
}

double len3(const cam::Point3 &a, const cam::Point3 &b)
{
    return std::sqrt((b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y) + (b.z - a.z) * (b.z - a.z));
}

struct Rect {
    double x0, y0, x1, y1;
    bool ok() const { return x1 >= x0 && y1 >= y0; }
    bool contains(double x, double y) const { return x >= x0 - 1e-9 && x <= x1 + 1e-9 && y >= y0 - 1e-9 && y <= y1 + 1e-9; }
};

/// Un tramo del recorrido entre dos cruces con los bordes de las secciones.
struct Sub {
    cam::Point3 a, b;
    double feed = 0;
    int owner = -1;
    size_t move = 0;
};

void finishPiece(Piece &p, double radius)
{
    p.bounds = geo::BBox{};
    for (const auto &q : p.pts)
        p.bounds.extend(geo::Point(q.x, q.y));
    p.bounds.minX -= radius, p.bounds.minY -= radius, p.bounds.maxX += radius, p.bounds.maxY += radius;
}

/// Parte una trayectoria en el borde de las secciones (ver assignSections).
void splitTrajectory(const Trajectory &t, const gcode::Program &p, const SectionPlan &plan, bool hazardT,
                     std::vector<Piece> &out)
{
    const double r = t.toolDiameter / 2;
    const int last = static_cast<int>(plan.sections.size()) - 1;
    std::vector<Rect> inset;   // donde puede estar el centro de la herramienta en cada sección
    for (const auto &s : plan.sections)
        inset.push_back({s.x0 + r, s.y0 + r, s.x0 + s.w - r, s.y0 + s.h - r});
    const double reach = plan.fiducialDiameter / 2 + r + 0.5;
    auto nearFiducial = [&](const cam::Point3 &a, const cam::Point3 &b) {
        if (!hazardT)
            return false;
        for (const auto &f : plan.fiducials)
            if (segDistance(f.x, f.y, a.x, a.y, b.x, b.y) < reach)
                return true;
        return false;
    };
    // 1) Tramos entre los cruces con los bordes de todas las secciones
    std::vector<Sub> subs;
    for (size_t k = t.firstMove; k <= t.lastMove && k < p.moves.size(); ++k) {
        const auto &m = p.moves[k];
        const double feed = m.kind == gcode::MoveKind::Rapid || m.feed <= 0 ? t.feed : m.feed;
        std::vector<double> ts = {0.0, 1.0};
        const double dx = m.to.x - m.from.x, dy = m.to.y - m.from.y;
        for (const auto &R : inset) {
            if (!R.ok())
                continue;
            for (double c : {R.x0, R.x1})
                if ((m.from.x - c) * (m.to.x - c) < 0)
                    ts.push_back((c - m.from.x) / dx);
            for (double c : {R.y0, R.y1})
                if ((m.from.y - c) * (m.to.y - c) < 0)
                    ts.push_back((c - m.from.y) / dy);
        }
        std::sort(ts.begin(), ts.end());
        ts.erase(std::unique(ts.begin(), ts.end(), [](double a, double b) { return std::fabs(a - b) < 1e-12; }), ts.end());
        for (size_t i = 0; i + 1 < ts.size(); ++i)
            subs.push_back({lerp3(m.from, m.to, ts[i]), lerp3(m.from, m.to, ts[i + 1]), feed, -1, k});
    }
    // 2) Sección de cada tramo: la misma que el anterior mientras lo contenga; si no, la primera
    //    que lo contiene (cerca de un fiducial, solo la última)
    int cur = -1;
    for (auto &s : subs) {
        const double mx = (s.a.x + s.b.x) / 2, my = (s.a.y + s.b.y) / 2;
        const bool onlyLast = nearFiducial(s.a, s.b);
        auto ok = [&](int k) { return k >= 0 && inset[static_cast<size_t>(k)].ok() && inset[static_cast<size_t>(k)].contains(mx, my) && (!onlyLast || k == last); };
        if (!ok(cur)) {
            cur = -1;
            for (int k = 0; k <= last && cur < 0; ++k)
                if (ok(k))
                    cur = k;
        }
        s.owner = cur;
    }
    // 3) Trozos: tramos seguidos de la misma sección
    const size_t first = out.size();
    for (size_t i = 0; i < subs.size();) {
        size_t j = i;
        while (j + 1 < subs.size() && subs[j + 1].owner == subs[i].owner)
            ++j;
        Piece pc;
        pc.trajectory = t.id;
        pc.program = t.program;
        pc.section = subs[i].owner;
        pc.whole = false;
        pc.toolDiameter = t.toolDiameter;
        pc.startsAtCut = i > 0;
        pc.endsAtCut = j + 1 < subs.size();
        pc.firstMove = subs[i].move;
        pc.lastMove = subs[j].move;
        // Traslape: el trozo que empieza en un corte repasa el final del anterior
        if (pc.startsAtCut && pc.section >= 0 && plan.overlap > 0) {
            std::vector<cam::Point3> back;
            std::vector<double> backFeeds;
            double need = plan.overlap;
            for (size_t k = i; k-- > 0 && need > 1e-12;) {
                const double L = len3(subs[k].a, subs[k].b);
                if (L <= need) {
                    back.push_back(subs[k].a);
                    backFeeds.push_back(subs[k].feed);
                    need -= L;
                } else {
                    back.push_back(lerp3(subs[k].b, subs[k].a, need / L));
                    backFeeds.push_back(subs[k].feed);
                    need = 0;
                }
            }
            pc.overlapLength = plan.overlap - need;
            for (size_t k = back.size(); k-- > 0;) {
                pc.pts.push_back(back[k]);
                pc.feeds.push_back(backFeeds[k]);
            }
        }
        pc.pts.push_back(subs[i].a);
        for (size_t k = i; k <= j; ++k) {
            pc.pts.push_back(subs[k].b);
            pc.feeds.push_back(subs[k].feed);
        }
        finishPiece(pc, t.toolDiameter / 2);
        out.push_back(std::move(pc));
        i = j + 1;
    }
    // ¿Cada trozo pasa por un fiducial?
    for (size_t k = first; k < out.size(); ++k) {
        auto &pc = out[k];
        for (size_t q = 0; q + 1 < pc.pts.size() && !pc.hazard; ++q)
            for (const auto &f : plan.fiducials)
                if (segDistance(f.x, f.y, pc.pts[q].x, pc.pts[q].y, pc.pts[q + 1].x, pc.pts[q + 1].y) < reach)
                    pc.hazard = true;
    }
}
} // namespace

SectionAssignment assignSections(const SectionPlan &plan, const std::vector<Trajectory> &all,
                                 const std::vector<const gcode::Program *> &programs)
{
    SectionAssignment a;
    a.perSection.assign(plan.sections.size(), 0);
    const int last = static_cast<int>(plan.sections.size()) - 1;
    for (const auto &t : all) {
        const gcode::Program *p = t.program >= 0 && t.program < static_cast<int>(programs.size())
                                      ? programs[static_cast<size_t>(t.program)]
                                      : nullptr;
        if (!p)
            continue;
        const bool hz = destroysFiducial(t, *p, plan.fiducials, plan.fiducialDiameter);
        int k = -1;
        if (hz) {
            if (last >= 0 && plan.sections[static_cast<size_t>(last)].contains(t.bounds))
                k = last;   // destruiría un fiducial: cuando ya no hacen falta
        } else {
            for (size_t s = 0; s < plan.sections.size() && k < 0; ++s)
                if (plan.sections[s].contains(t.bounds))
                    k = static_cast<int>(s);
        }
        if (k >= 0 || plan.sections.empty()) {
            Piece pc;
            pc.trajectory = t.id;
            pc.program = t.program;
            pc.section = k;
            pc.whole = true;
            pc.hazard = hz;
            pc.firstMove = t.firstMove;
            pc.lastMove = t.lastMove;
            pc.toolDiameter = t.toolDiameter;
            pc.bounds = t.bounds;
            a.pieces.push_back(std::move(pc));
        } else {
            const size_t before = a.pieces.size();
            splitTrajectory(t, *p, plan, hz, a.pieces);
            if (a.pieces.size() - before > 1)
                a.splitTrajectories.push_back(t.id);
        }
    }
    a.owner.assign(a.pieces.size(), -1);
    for (size_t i = 0; i < a.pieces.size(); ++i) {
        auto &pc = a.pieces[i];
        pc.id = static_cast<int>(i);
        if (i < plan.done.size() && plan.done[i]) {
            ++a.doneCount;
            continue;
        }
        if (pc.hazard)
            a.fiducialHazard.push_back(pc.id);
        if (pc.section < 0) {
            a.unplaceable.push_back(pc.id);
            continue;
        }
        a.owner[i] = pc.section;
        ++a.perSection[static_cast<size_t>(pc.section)];
    }
    return a;
}

std::string sectionsKey(const std::string &programsKey, const SectionPlan &plan)
{
    std::string s = programsKey + "|";
    char b[96];
    for (const auto &sec : plan.sections) {
        std::snprintf(b, sizeof b, "%.4f,%.4f,%.4f,%.4f;", sec.x0, sec.y0, sec.w, sec.h);
        s += b;
    }
    for (const auto &f : plan.fiducials) {
        std::snprintf(b, sizeof b, "f%.4f,%.4f;", f.x, f.y);
        s += b;
    }
    std::snprintf(b, sizeof b, "d%.4f;o%.4f", plan.fiducialDiameter, plan.overlap);
    s += b;
    return programsKey.empty() ? std::string() : calib::programsKey({s});
}

Diagnostics checkSectionPlan(const SectionPlan &plan, double boardW, double boardH, double travelX, double travelY)
{
    Diagnostics d;
    auto err = [&](const std::string &m) { d.push_back({Severity::Error, 0, m}); };
    auto warn = [&](const std::string &m) { d.push_back({Severity::Warning, 0, m}); };
    if (plan.sectionW > travelX + 1e-9 || plan.sectionH > travelY + 1e-9)
        err("La sección (" + fmt(plan.sectionW) + " × " + fmt(plan.sectionH) + " mm) es mayor que el recorrido de la máquina ("
            + fmt(travelX) + " × " + fmt(travelY) + " mm, $130/$131)");
    if (plan.sections.empty())
        err("No hay ninguna sección: añada al menos una");
    const double fr = plan.fiducialDiameter / 2;
    if (plan.fiducialKind == SectionPlan::FiducialKind::LaserMark && plan.fiducialDiameter > 2.0 + 1e-9)
        warn("Fiduciales marcados con el láser de Ø " + fmt(plan.fiducialDiameter, 2)
             + " mm: con taladros finos (Ø 0,8 a 1,5 mm) el haz se centra con más precisión");
    if (plan.fiducials.size() != 3) {
        err("Hacen falta 3 fiduciales (hay " + std::to_string(plan.fiducials.size()) + ")");
    } else {
        for (size_t i = 0; i < 3; ++i) {
            const auto &f = plan.fiducials[i];
            if (f.x - fr < 2 || f.y - fr < 2 || f.x + fr > boardW - 2 || f.y + fr > boardH - 2)
                err("El fiducial " + std::to_string(i + 1) + " está fuera de la placa o a menos de 2 mm del borde");
        }
        // El ajuste es rígido: alineados valen; lo que cuenta es la separación
        const double d = fiducialSeparation(plan.fiducials);
        bool coincide = false;
        for (size_t i = 0; i < 3; ++i)
            for (size_t j = i + 1; j < 3; ++j)
                coincide = coincide
                           || std::hypot(plan.fiducials[i].x - plan.fiducials[j].x, plan.fiducials[i].y - plan.fiducials[j].y)
                                  < plan.fiducialDiameter + 1;
        if (d < 10)
            err("Los fiduciales están a menos de 10 mm entre sí (separación máxima " + fmt(d, 1)
                + " mm): el giro no quedaría determinado. Sepárelos (pueden estar en línea)");
        else if (coincide)
            err("Dos fiduciales se tocan o coinciden: sepárelos");
        else if (!plan.sections.empty()) {
            const double e = planEdgeError(plan);
            if (e > 0.1)
                warn("Con los fiduciales a " + fmt(d, 0) + " mm como mucho, el error estimado en el extremo de la sección es ≈ "
                     + fmt(e, 2) + " mm (más de 0,1): sepárelos más");
        }
    }
    if (plan.overlap > 0 && (plan.sectionW + 2 * plan.overlap > travelX + 1e-9 || plan.sectionH + 2 * plan.overlap > travelY + 1e-9))
        warn("Con el traslape (" + fmt(plan.overlap, 2) + " mm), donde una trayectoria se parte la herramienta repasa "
             "hasta esa distancia fuera de la sección, y la sección ocupa ya todo el recorrido: reduzca la sección o el traslape");
    // Cada sección, a la vez que los tres fiduciales, cabe en el recorrido
    for (size_t s = 0; s < plan.sections.size(); ++s) {
        const auto &sec = plan.sections[s];
        if (sec.w > travelX + 1e-9 || sec.h > travelY + 1e-9)
            err("La sección " + std::to_string(s + 1) + " es mayor que el recorrido de la máquina");
        // Que una sección salga de la placa es normal (bordes, placas estrechas): no se avisa
        (void)boardW, (void)boardH;
        if (plan.fiducials.size() != 3)
            continue;
        double x0 = sec.x0, y0 = sec.y0, x1 = sec.x0 + sec.w, y1 = sec.y0 + sec.h;
        for (const auto &f : plan.fiducials)
            x0 = std::min(x0, f.x - fr), y0 = std::min(y0, f.y - fr), x1 = std::max(x1, f.x + fr), y1 = std::max(y1, f.y + fr);
        if (x1 - x0 > travelX + 1e-9 || y1 - y0 > travelY + 1e-9)
            err("Desde la sección " + std::to_string(s + 1) + " no se alcanzan los tres fiduciales: la sección y los "
                "fiduciales ocupan " + fmt(x1 - x0) + " × " + fmt(y1 - y0) + " mm y el recorrido es " + fmt(travelX) + " × "
                + fmt(travelY) + " mm. Acerque los fiduciales al centro de la placa o reduzca la sección");
    }
    // Primera colocación: la esquina X0 Y0 (bordes) y los fiduciales (se taladran desde ahí)
    if (plan.fiducials.size() == 3) {
        double x1 = 0, y1 = 0;
        for (const auto &f : plan.fiducials)
            x1 = std::max(x1, f.x + fr), y1 = std::max(y1, f.y + fr);
        if (x1 > travelX + 1e-9 || y1 > travelY + 1e-9)
            err("Desde la primera colocación (esquina X0 Y0) no se alcanzan los fiduciales para taladrarlos: ocupan "
                + fmt(x1) + " × " + fmt(y1) + " mm desde la esquina y el recorrido es " + fmt(travelX) + " × " + fmt(travelY)
                + " mm");
    }
    return d;
}

double fiducialSeparation(const std::vector<geo::Point> &f)
{
    double d = 0;
    for (size_t i = 0; i < f.size(); ++i)
        for (size_t j = i + 1; j < f.size(); ++j)
            d = std::max(d, std::hypot(f[i].x - f[j].x, f[i].y - f[j].y));
    return d;
}

double sectionEdgeError(const Section &s, const std::vector<geo::Point> &f, double sigma)
{
    const double d = fiducialSeparation(f);
    if (f.empty() || d < 1e-9)
        return 1e9;
    double cx = 0, cy = 0;
    for (const auto &p : f)
        cx += p.x, cy += p.y;
    cx /= static_cast<double>(f.size()), cy /= static_cast<double>(f.size());
    double r = 0;
    for (double x : {s.x0, s.x0 + s.w})
        for (double y : {s.y0, s.y0 + s.h})
            r = std::max(r, std::hypot(x - cx, y - cy));
    return r * sigma / d;
}

double planEdgeError(const SectionPlan &plan, double sigma)
{
    double e = 0;
    for (const auto &s : plan.sections)
        e = std::max(e, sectionEdgeError(s, plan.fiducials, sigma));
    return e;
}

bool suggestFiducialsInOverlap(const SectionPlan &plan, double boardW, double boardH, std::vector<geo::Point> &out)
{
    if (plan.sections.size() < 2)
        return false;
    // Lo común a todas las secciones, dentro de la placa y con margen para el agujero
    const double m = plan.fiducialDiameter / 2 + 3;
    double x0 = m, y0 = m, x1 = boardW - m, y1 = boardH - m;
    for (const auto &s : plan.sections)
        x0 = std::max(x0, s.x0 + m), y0 = std::max(y0, s.y0 + m), x1 = std::min(x1, s.x0 + s.w - m), y1 = std::min(y1, s.y0 + s.h - m);
    if (x1 < x0 || y1 < y0 || std::min(x1 - x0, y1 - y0) >= 60 - 2 * m)
        return false;
    // A lo largo del lado largo: los extremos y el centro
    out.clear();
    if (x1 - x0 >= y1 - y0) {
        const double y = (y0 + y1) / 2;
        out = {geo::Point(x0, y), geo::Point((x0 + x1) / 2, y), geo::Point(x1, y)};
    } else {
        const double x = (x0 + x1) / 2;
        out = {geo::Point(x, y0), geo::Point(x, (y0 + y1) / 2), geo::Point(x, y1)};
    }
    return fiducialSeparation(out) >= 10;
}

Rigid2D nominalPlacement(const Section &s)
{
    Rigid2D t;
    t.tx = -s.x0;
    t.ty = -s.y0;
    return t;
}

SectionProgram sectionProgram(const std::string &text, const gcode::Program &p, const std::vector<Trajectory> &all,
                              const std::vector<Piece> &pieces, const std::vector<int> &ids, double safeZ)
{
    SectionProgram sp;
    const auto lines = splitLines(text);
    // Estado de cada línea: mm (las líneas se copian tal cual y las de ir y volver se escriben en
    // mm), modo de distancia (G90/G91) y si ya se conoce la posición absoluta en X e Y. Las líneas
    // G28/G30 (volver a casa, típicas de Fusion con G91 en la cabecera y el pie) no son de ninguna
    // trayectoria y no se copian: la sección sube a Z seguro por su cuenta, y un G28 X Y llevado a
    // otra colocación iría a un sitio inesperado
    std::vector<char> incremental(lines.size() + 2, 0), known(lines.size() + 2, 0), homeLine(lines.size() + 2, 0);
    {
        bool inc = false, kx = false, ky = false;
        for (size_t i = 0; i < lines.size(); ++i) {
            const int ln = static_cast<int>(i + 1);
            bool home = false;
            for (double g : gWords(lines[i])) {
                if (std::fabs(g - 20) < 1e-6)
                    sp.diagnostics.push_back({Severity::Error, ln,
                                              "Línea " + std::to_string(ln)
                                                  + ": el corte por secciones necesita el programa en mm (G21), no en pulgadas (G20)"});
                if (std::fabs(g - 90) < 1e-6)
                    inc = false;
                if (std::fabs(g - 91) < 1e-6)
                    inc = true;
                if (std::fabs(g - 28) < 1e-6 || std::fabs(g - 30) < 1e-6)
                    home = true;
            }
            homeLine[static_cast<size_t>(ln)] = home;
            incremental[static_cast<size_t>(ln)] = inc;
            // ¿Trae X o Y? (absolutos: la posición en ese eje queda conocida; tras G28/G30, desconocida)
            std::string u;
            int paren = 0;
            for (char ch : lines[i]) {
                if (ch == '(')
                    ++paren;
                else if (ch == ')')
                    paren = std::max(0, paren - 1);
                else if (ch == ';')
                    break;
                else if (!paren)
                    u.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
            }
            const bool hasX = u.find('X') != std::string::npos, hasY = u.find('Y') != std::string::npos;
            if (home) {
                if (hasX)
                    kx = false;
                if (hasY)
                    ky = false;
            } else if (!inc) {
                kx = kx || hasX;
                ky = ky || hasY;
            }
            known[static_cast<size_t>(ln)] = kx && ky;
        }
    }
    if (hasErrors(sp.diagnostics))
        return sp;
    std::ostringstream o;
    int n = 0;
    auto emit = [&](const std::string &l, int traj) {
        o << l << '\n';
        sp.lineTrajectory.push_back(traj);
        ++n;
    };
    // Plano de los arcos vigente en cada línea (G17/G18/G19)
    std::vector<int> plane(lines.size() + 1, 17);
    int cur = 17;
    for (size_t i = 0; i < lines.size(); ++i) {
        for (double g : gWords(lines[i]))
            for (int pl : {17, 18, 19})
                if (std::fabs(g - pl) < 1e-6)
                    cur = pl;
        plane[i + 1] = cur;
    }
    emit("(Adza: seccion con " + std::to_string(ids.size()) + " trozos)", -1);
    emit("G21 G90 G94 G17", -1);
    int curPlane = 17, curDir = 0;
    double curS = -1, curTool = -1;
    for (int id : ids) {
        if (id < 0 || id >= static_cast<int>(pieces.size()))
            continue;
        const Piece &pc = pieces[static_cast<size_t>(id)];
        if (pc.trajectory < 0 || pc.trajectory >= static_cast<int>(all.size()))
            continue;
        const Trajectory &t = all[static_cast<size_t>(pc.trajectory)];
        // Láser (M4): sin subir a Z seguro ni bajar en G1 entre trozos (el haz se encendería en la
        // bajada y Z cambiaría el foco): el G0 lo lleva apagado a la Z del original
        const bool laserT = t.laser;
        if (!laserT)
            emit("G0 Z" + num(safeZ), -1);
        if (curTool >= 0 && std::fabs(curTool - t.toolDiameter) > 1e-6)
            emit("M5 M0 (cambio de herramienta: fresa de " + num(t.toolDiameter) + " mm)", -1), curDir = 0;
        curTool = t.toolDiameter;
        if (t.spindleDir != curDir || std::fabs(t.spindle - curS) > 1e-9) {
            emit(t.spindleDir == 0 ? std::string("M5") : (t.spindleDir == 4 ? "M4 S" : "M3 S") + num(t.spindle), -1);
            curDir = t.spindleDir, curS = t.spindle;
        }
        // Un recorrido ya en coordenadas absolutas (trozo partido, o trayectoria con tramos en G91
        // convertidos con las posiciones del intérprete): entra desde arriba hasta la Z del
        // original en su primer punto (con el avance de entrada) y sigue en G1
        auto emitPath = [&](const std::vector<cam::Point3> &pts, const std::vector<double> &feeds) {
            if (pts.size() < 2)
                return;
            const auto &a = pts.front();
            emit("G0 X" + num(a.x) + " Y" + num(a.y), pc.id);
            if (laserT) {
                emit("G0 Z" + num(a.z), pc.id);
                double lf = -1;
                for (size_t q = 1; q < pts.size(); ++q) {
                    const auto &b = pts[q];
                    const double f = q - 1 < feeds.size() && feeds[q - 1] > 0 ? feeds[q - 1] : t.feed;
                    std::string l = "G1 X" + num(b.x) + " Y" + num(b.y) + " Z" + num(b.z);
                    if (std::fabs(f - lf) > 1e-9)
                        l += " F" + num(f), lf = f;
                    emit(l, pc.id);
                }
                return;
            }
            const double above = std::max(a.z, 0.5);
            if (above < safeZ - 1e-9)
                emit("G0 Z" + num(above), pc.id);
            double feed = -1;
            if (a.z < above - 1e-9) {
                feed = t.feed > 0 ? t.feed : 100.0;
                emit("G1 Z" + num(a.z) + " F" + num(feed), pc.id);
            }
            for (size_t q = 1; q < pts.size(); ++q) {
                const auto &b = pts[q];
                const double f = q - 1 < feeds.size() && feeds[q - 1] > 0 ? feeds[q - 1] : t.feed;
                std::string l = "G1 X" + num(b.x) + " Y" + num(b.y) + " Z" + num(b.z);
                if (std::fabs(f - feed) > 1e-9)
                    l += " F" + num(f), feed = f;
                emit(l, pc.id);
            }
        };
        if (!pc.whole) {
            emitPath(pc.pts, pc.feeds);
            continue;
        }
        // ¿Algún tramo de la trayectoria en G91? Se escribe en absoluto con las posiciones del
        // intérprete (si se conoce la posición de partida; si no, no se puede colocar)
        bool incr = false;
        for (int l = t.firstLine; l <= t.lastLine && l <= static_cast<int>(lines.size()); ++l)
            incr = incr || (incremental[static_cast<size_t>(l)] && !homeLine[static_cast<size_t>(l)]);
        if (incr) {
            const int before = std::max(0, t.firstLine - 1);
            if (!known[static_cast<size_t>(before)]) {
                sp.diagnostics.push_back(
                    {Severity::Error, t.firstLine,
                     "Línea " + std::to_string(t.firstLine)
                         + ": tramo de corte en coordenadas incrementales (G91) sin una posición absoluta conocida antes "
                           "(falta un movimiento con X e Y en G90): no se puede llevar a la colocación de la sección"});
                sp.text.clear();
                return sp;
            }
            std::vector<cam::Point3> pts;
            std::vector<double> feeds;
            pts.push_back(p.moves[t.firstMove].from);
            for (size_t k = t.firstMove; k <= t.lastMove && k < p.moves.size(); ++k) {
                pts.push_back(p.moves[k].to);
                feeds.push_back(p.moves[k].kind == gcode::MoveKind::Rapid || p.moves[k].feed <= 0 ? t.feed : p.moves[k].feed);
            }
            emitPath(pts, feeds);
            continue;
        }
        emit("G0 X" + num(t.startX) + " Y" + num(t.startY), pc.id);
        const double above = std::max(p.moves[t.firstMove].from.z, 0.5);
        if (laserT)
            emit("G0 Z" + num(p.moves[t.firstMove].from.z), pc.id);   // a la Z (foco) del original, apagado
        else if (above < safeZ - 1e-9)
            emit("G0 Z" + num(above), pc.id);
        const int pl = t.firstLine >= 1 && t.firstLine <= static_cast<int>(lines.size()) ? plane[static_cast<size_t>(t.firstLine - 1)]
                                                                                          : 17;
        if (pl != curPlane)
            emit("G" + std::to_string(pl), pc.id), curPlane = pl;
        if (t.feed > 0)
            emit("F" + num(t.feed), pc.id);
        for (int l = t.firstLine; l <= t.lastLine && l <= static_cast<int>(lines.size()); ++l)
            if (!homeLine[static_cast<size_t>(l)])   // (G28/G30 nunca: ver arriba)
                emit(lines[static_cast<size_t>(l - 1)], pc.id);
        curPlane = plane[static_cast<size_t>(std::min<int>(t.lastLine, static_cast<int>(lines.size())))];
    }
    emit("G0 Z" + num(safeZ), -1);
    emit("M5", -1);
    emit("M30", -1);
    sp.text = o.str();
    (void)n;
    return sp;
}

std::vector<int> trajectoriesConfirmed(const SectionProgram &sp, const std::vector<char> &confirmed)
{
    std::vector<int> ids;
    std::vector<int> state;   // por trayectoria: 1 = todas sus líneas confirmadas, 0 = alguna no
    int maxId = -1;
    for (int t : sp.lineTrajectory)
        maxId = std::max(maxId, t);
    state.assign(static_cast<size_t>(maxId + 1), -1);
    for (size_t i = 0; i < sp.lineTrajectory.size(); ++i) {
        const int t = sp.lineTrajectory[i];
        if (t < 0)
            continue;
        const bool ok = i < confirmed.size() && confirmed[i];
        auto &s = state[static_cast<size_t>(t)];
        s = (s == -1 ? 1 : s) && ok ? 1 : 0;
    }
    for (size_t t = 0; t < state.size(); ++t)
        if (state[t] == 1)
            ids.push_back(static_cast<int>(t));
    return ids;
}

std::string programsKey(const std::vector<std::string> &texts)
{
    unsigned long long h = 1469598103934665603ULL;
    for (const auto &t : texts) {
        for (unsigned char c : t)
            h = (h ^ c) * 1099511628211ULL;
        h = (h ^ 0xff) * 1099511628211ULL;
    }
    char b[24];
    std::snprintf(b, sizeof b, "%016llx", h);
    return b;
}

double fineFiducialDrillDepth(double thickness, double extra)
{
    return std::max(0.0, thickness) + std::max(0.0, extra);
}

gcode::Affine2D sectionAffine(const Rigid2D &t, bool laser, double offX, double offY)
{
    gcode::Affine2D af;
    const double c = std::cos(t.angleRad), s = std::sin(t.angleRad);
    af.a = c, af.b = -s, af.c = s, af.d = c, af.e = t.tx, af.f = t.ty;
    if (laser)
        af.e -= offX, af.f -= offY;
    return af;
}

ToolOffsetEstimate estimateToolOffset(const std::vector<geo::Point> &holes, const std::vector<geo::Point> &spindleAt,
                                      double maxSpread, double maxOffset)
{
    ToolOffsetEstimate r;
    const size_t n = std::min(holes.size(), spindleAt.size());
    if (n == 0 || holes.size() != spindleAt.size()) {
        r.message = "Faltan pares agujero ↔ posición para calcular el desfase";
        return r;
    }
    std::vector<geo::Point> d;
    for (size_t i = 0; i < n; ++i) {
        d.push_back(geo::Point(holes[i].x - spindleAt[i].x, holes[i].y - spindleAt[i].y));
        r.dx += d.back().x, r.dy += d.back().y;
    }
    r.n = static_cast<int>(n);
    r.dx /= static_cast<double>(n), r.dy /= static_cast<double>(n);
    for (const auto &q : d)
        r.spread = std::max(r.spread, std::hypot(q.x - r.dx, q.y - r.dy));
    if (r.spread > maxSpread + 1e-12) {
        r.message = "Los agujeros no dan el mismo desfase (dispersión " + fmt(r.spread, 3)
                    + " mm): ¿se movió la placa o se desvió la broca?";
        return r;
    }
    if (std::hypot(r.dx, r.dy) > maxOffset + 1e-12) {
        r.message = "Desfase de " + fmt(std::hypot(r.dx, r.dy), 1) + " mm: demasiado grande, ¿es el agujero correcto?";
        return r;
    }
    r.ok = true;
    return r;
}

double fiducialDrillDepth(double thickness, double ballRadius, double contactDepth)
{
    if (contactDepth > 0)
        // La punta baja h + r al medir: el agujero, 1 mm más (nunca más que atravesar la placa)
        return std::min(thickness + 0.3, contactDepth + ballRadius + 1.0);
    double tip = -thickness / 2, rEff = ballRadius;
    wallProbeDepth(ballRadius, thickness, tip, rEff);
    return std::min(thickness + 0.3, -tip + ballRadius + 1.5);
}

std::string fiducialDrillProgram(const std::vector<geo::Point> &centers, double holeDiameter, double depth, double safeZ,
                                 const FiducialDrillOptions &o, Diagnostics &d)
{
    using Tool = FiducialDrillOptions::Tool;
    const bool mill = o.tool == Tool::EndMill;
    const double toolD = mill ? o.toolDiameter : holeDiameter;
    if (mill) {
        if (toolD > holeDiameter + 1e-9) {
            d.push_back({Severity::Error, 0,
                         "La fresa (Ø " + fmt(toolD, 2) + " mm) es mayor que los fiduciales (Ø " + fmt(holeDiameter, 2)
                             + " mm): use una fresa más fina o la broca"});
            return {};
        }
        if (o.helixPitch <= 0 || o.feed <= 0) {
            d.push_back({Severity::Error, 0, "Indique el paso de la hélice y el avance de la fresa"});
            return {};
        }
    }
    if (toolD > 0 && depth / toolD > 5)
        d.push_back({Severity::Warning, 0,
                     "La herramienta es fina para la profundidad (" + fmt(depth, 1) + " mm con Ø " + fmt(toolD, 2)
                         + " mm, más de 5 veces su diámetro): puede romperse o desviarse; use una más gruesa o baje despacio"});
    const bool direct = !mill || std::fabs(toolD - holeDiameter) < 1e-6;
    if (mill && direct)
        d.push_back({Severity::Warning, 0,
                     "La fresa es del mismo diámetro que los fiduciales: se taladra de una bajada, como con una broca (la "
                     "fresa plana no saca bien la viruta: baje despacio)"});
    std::ostringstream o2;
    o2 << "(Adza: taladrar los fiduciales del corte por secciones, " << (mill ? "fresa" : "broca") << " de "
       << num(toolD) << " mm, agujeros de " << num(holeDiameter) << " mm, profundidad " << num(depth) << " mm)\n";
    o2 << "G21 G90 G94 G17\nM3 S" << num(o.spindle) << "\nG4 P2\n";
    const double R = holeDiameter / 2, r = toolD / 2, rp = R - r;
    for (const auto &c : centers) {
        o2 << "G0 Z" << num(safeZ) << "\nG0 X" << num(c.x) << " Y" << num(c.y) << "\n";
        if (direct) {
            o2 << "G1 Z" << num(-depth) << " F" << num(mill ? std::min(o.feed, o.plungeFeed) : o.plungeFeed) << "\nG0 Z"
               << num(safeZ) << "\n";
            continue;
        }
        // Anillos: el interior deja limpio el centro (radio ≤ r); los siguientes, cada 0,8·Ø
        std::vector<double> rings;
        if (rp <= r) {
            rings.push_back(rp);
        } else {
            for (double rho = 0.9 * r; rho < rp - 1e-9; rho += 0.8 * toolD)
                rings.push_back(rho);
            rings.push_back(rp);
        }
        for (double rho : rings) {
            // Entrada desde el centro con rampa hasta el anillo, en la superficie
            o2 << "G0 Z0.5\nG1 X" << num(c.x + rho) << " Y" << num(c.y) << " Z0 F" << num(o.feed) << "\n";
            double z = 0;
            while (z - o.helixPitch > -depth + 1e-9) {
                z -= o.helixPitch;
                o2 << "G2 X" << num(c.x + rho) << " Y" << num(c.y) << " Z" << num(z) << " I" << num(-rho) << " J0\n";
            }
            o2 << "G2 X" << num(c.x + rho) << " Y" << num(c.y) << " Z" << num(-depth) << " I" << num(-rho) << " J0\n";
            // Una vuelta más a la profundidad: pared limpia y diámetro exacto
            o2 << "G2 X" << num(c.x + rho) << " Y" << num(c.y) << " I" << num(-rho) << " J0\n";
            o2 << "G1 X" << num(c.x) << " Y" << num(c.y) << "\n";   // al centro (ya vaciado)
        }
        o2 << "G0 Z" << num(safeZ) << "\n";
    }
    o2 << "M5\nM30\n";
    return o2.str();
}

std::vector<cam::Point3> pieceGeometry(const Piece &pc, const std::vector<const gcode::Program *> &programs)
{
    if (!pc.whole || !pc.pts.empty())
        return pc.pts;
    std::vector<cam::Point3> out;
    if (pc.program < 0 || pc.program >= static_cast<int>(programs.size()) || !programs[static_cast<size_t>(pc.program)])
        return out;
    const auto &mv = programs[static_cast<size_t>(pc.program)]->moves;
    for (size_t i = pc.firstMove; i <= pc.lastMove && i < mv.size(); ++i) {
        if (out.empty())
            out.push_back(mv[i].from);
        out.push_back(mv[i].to);
    }
    return out;
}

DoneRemap remapDone(const SectionAssignment &oldA, const std::vector<const gcode::Program *> &oldPrograms,
                    const std::vector<char> &oldDone, const SectionAssignment &newA,
                    const std::vector<const gcode::Program *> &newPrograms, double tol)
{
    DoneRemap r;
    std::vector<std::vector<cam::Point3>> oldG, newG;
    for (const auto &pc : oldA.pieces)
        oldG.push_back(pieceGeometry(pc, oldPrograms));
    for (const auto &pc : newA.pieces)
        newG.push_back(pieceGeometry(pc, newPrograms));
    auto close = [&](const cam::Point3 &a, const cam::Point3 &b) {
        return std::fabs(a.x - b.x) <= tol && std::fabs(a.y - b.y) <= tol && std::fabs(a.z - b.z) <= tol;
    };
    auto same = [&](size_t o, size_t n) {
        const auto &a = oldG[o], &b = newG[n];
        if (a.size() != b.size() || a.empty())
            return false;
        if (std::fabs(oldA.pieces[o].toolDiameter - newA.pieces[n].toolDiameter) > 1e-6)
            return false;
        if (!close(a.front(), b.front()) || !close(a.back(), b.back()))
            return false;
        for (size_t i = 0; i < a.size(); ++i)
            if (!close(a[i], b[i]))
                return false;
        return true;
    };
    std::vector<char> used(oldA.pieces.size(), 0);
    r.done.assign(newA.pieces.size(), 0);
    size_t hint = 0;   // normalmente en el mismo orden: se busca primero desde el siguiente al último emparejado
    for (size_t n = 0; n < newA.pieces.size(); ++n) {
        size_t match = oldA.pieces.size();
        for (size_t step = 0; step < oldA.pieces.size(); ++step) {
            const size_t o = (hint + step) % oldA.pieces.size();
            if (!used[o] && same(o, n)) {
                match = o;
                break;
            }
        }
        if (match < oldA.pieces.size()) {
            used[match] = 1;
            hint = match + 1;
            ++r.same;
            const bool d = match < oldDone.size() && oldDone[match];
            r.done[n] = d ? 1 : 0;
            r.keptDone += d;
        } else {
            ++r.changed;
        }
    }
    for (size_t o = 0; o < oldA.pieces.size(); ++o)
        if (!used[o]) {
            ++r.removed;
            r.lostDone += o < oldDone.size() && oldDone[o];
        }
    return r;
}

std::vector<OpKind> classifyPieces(const SectionAssignment &a, const std::vector<const gcode::Program *> &programs,
                                   double thickness)
{
    std::vector<OpKind> k(a.pieces.size(), OpKind::Other);
    for (size_t i = 0; i < a.pieces.size(); ++i) {
        const auto g = pieceGeometry(a.pieces[i], programs);
        double zmin = 0;
        bool xyInside = false;   // algún avance en XY dentro del material
        for (size_t j = 0; j < g.size(); ++j) {
            zmin = std::min(zmin, g[j].z);
            if (j > 0 && std::min(g[j].z, g[j - 1].z) < -0.01
                && std::hypot(g[j].x - g[j - 1].x, g[j].y - g[j - 1].y) > 0.01)
                xyInside = true;
        }
        if (thickness > 0 && zmin <= -(thickness - 0.1))
            k[i] = OpKind::Through;
        else if (!xyInside && zmin < -0.01)
            k[i] = OpKind::Drill;
    }
    return k;
}

std::vector<CutGroup> groupPieces(const SectionAssignment &a, const std::vector<int> &ids, int section,
                                  const std::vector<OpKind> &kinds)
{
    std::vector<CutGroup> g;
    for (int id : ids) {
        if (id < 0 || id >= static_cast<int>(a.pieces.size()))
            continue;
        const Piece &pc = a.pieces[static_cast<size_t>(id)];
        const OpKind kd = static_cast<size_t>(id) < kinds.size() ? kinds[static_cast<size_t>(id)] : OpKind::Other;
        // Solo se une al anterior si es del mismo programa, herramienta y tipo (consecutivo)
        if (g.empty() || g.back().program != pc.program || std::fabs(g.back().tool - pc.toolDiameter) > 1e-6 || g.back().kind != kd)
            g.push_back(CutGroup{section, pc.program, pc.toolDiameter, kd, {}});
        g.back().pieces.push_back(id);
    }
    return g;
}

std::vector<CutGroup> orderGroups(std::vector<CutGroup> groups, bool automatic, double lastTool)
{
    if (!automatic || groups.size() < 2)
        return groups;
    // Una cadena por programa (su orden se respeta); se elige cada vez entre las cabezas
    std::vector<int> programs;
    for (const auto &g : groups)
        if (std::find(programs.begin(), programs.end(), g.program) == programs.end())
            programs.push_back(g.program);
    std::vector<std::vector<CutGroup>> chains(programs.size());
    for (auto &g : groups)
        chains[static_cast<size_t>(std::find(programs.begin(), programs.end(), g.program) - programs.begin())].push_back(g);
    std::vector<size_t> head(chains.size(), 0);
    std::vector<CutGroup> out;
    double cur = lastTool;
    for (size_t n = 0; n < groups.size(); ++n) {
        int best = -1;
        for (size_t c = 0; c < chains.size(); ++c) {
            if (head[c] >= chains[c].size())
                continue;
            const CutGroup &h = chains[c][head[c]];
            if (best < 0) {
                best = static_cast<int>(c);
                continue;
            }
            const CutGroup &b = chains[static_cast<size_t>(best)][head[static_cast<size_t>(best)]];
            const bool sameH = std::fabs(h.tool - cur) < 1e-6, sameB = std::fabs(b.tool - cur) < 1e-6;
            if (h.kind < b.kind || (h.kind == b.kind && sameH && !sameB))
                best = static_cast<int>(c);   // (a igualdad, el primero: orden de importación)
        }
        const size_t c = static_cast<size_t>(best);
        out.push_back(chains[c][head[c]++]);
        cur = out.back().tool;
    }
    return out;
}

int toolChanges(const std::vector<CutGroup> &order, double lastTool)
{
    int n = 0;
    double cur = lastTool;
    for (const auto &g : order) {
        if (cur > 0 && std::fabs(g.tool - cur) > 1e-6)
            ++n;
        cur = g.tool;
    }
    return n;
}

std::vector<CutGroup> plannedCutOrder(const SectionAssignment &a, int sections, const std::vector<char> &noMix,
                                      bool automatic, double lastTool, const std::function<std::vector<int>(int)> &idsOf,
                                      const std::vector<OpKind> &kinds)
{
    std::vector<CutGroup> out;
    auto isNoMix = [&](int p) { return p >= 0 && p < static_cast<int>(noMix.size()) && noMix[static_cast<size_t>(p)]; };
    for (int block = 0; block < 2; ++block)
        for (int k = 0; k < sections; ++k) {
            std::vector<CutGroup> mine;
            for (auto &g : groupPieces(a, idsOf(k), k, kinds))
                if (isNoMix(g.program) == (block == 0))
                    mine.push_back(std::move(g));
            for (auto &g : orderGroups(std::move(mine), automatic, lastTool)) {
                lastTool = g.tool;
                out.push_back(std::move(g));
            }
        }
    return out;
}

std::vector<PlanStep> cutPlanSteps(const SectionAssignment &a, int sections, bool byOperation, const std::vector<char> &noMix,
                                   bool automatic, double lastTool, const std::function<std::vector<int>(int)> &idsOf,
                                   const std::vector<OpKind> &kinds, const std::vector<std::string> &programNames,
                                   const std::vector<std::string> &manualOrder)
{
    // Grupos de cada sección (en su orden natural) con su clave
    auto keyOf = [&](const CutGroup &g, int ordinal) {
        char b[64];
        std::snprintf(b, sizeof b, "%.3f", g.tool);
        const std::string name = g.program >= 0 && g.program < static_cast<int>(programNames.size())
                                     ? programNames[static_cast<size_t>(g.program)]
                                     : std::to_string(g.program);
        return "S" + std::to_string(g.section) + "|" + name + "|" + b + "|" + std::to_string(static_cast<int>(g.kind)) + "|"
               + std::to_string(ordinal);
    };
    std::vector<std::vector<CutGroup>> per(static_cast<size_t>(std::max(0, sections)));
    std::vector<std::vector<std::string>> perKeys(per.size());
    for (int k = 0; k < sections; ++k) {
        per[static_cast<size_t>(k)] = groupPieces(a, idsOf(k), k, kinds);
        std::map<std::string, int> count;
        for (const auto &g : per[static_cast<size_t>(k)]) {
            const std::string base = keyOf(g, 0);
            perKeys[static_cast<size_t>(k)].push_back(keyOf(g, count[base]++));
        }
    }
    auto keyFor = [&](const CutGroup &g) {
        const auto &gs = per[static_cast<size_t>(g.section)];
        for (size_t i = 0; i < gs.size(); ++i)
            if (gs[i].pieces == g.pieces)
                return perKeys[static_cast<size_t>(g.section)][i];
        return std::string();
    };
    std::vector<CutGroup> order;
    if (byOperation) {
        // Cada operación en todas las secciones antes de la siguiente. Las operaciones salen de todo lo
        // que falta junto (en el orden de los programas), así no dependen de qué sección va primero
        std::vector<int> all;
        for (int k = 0; k < sections; ++k) {
            const auto ids = idsOf(k);
            all.insert(all.end(), ids.begin(), ids.end());
        }
        std::sort(all.begin(), all.end());
        const auto ops = orderGroups(groupPieces(a, all, -1, kinds), automatic, lastTool);
        std::map<int, size_t> opOf;
        for (size_t o = 0; o < ops.size(); ++o)
            for (int id : ops[o].pieces)
                opOf[id] = o;
        for (size_t o = 0; o < ops.size(); ++o)
            for (int k = 0; k < sections; ++k)
                for (const auto &g : per[static_cast<size_t>(k)])
                    if (!g.pieces.empty() && opOf[g.pieces.front()] == o)
                        order.push_back(g);
    } else {
        order = plannedCutOrder(a, sections, noMix, automatic, lastTool, idsOf, kinds);
    }
    std::vector<PlanStep> steps;
    for (const auto &g : order) {
        PlanStep s;
        s.g = g;
        s.key = keyFor(g);
        for (int id : g.pieces)
            s.hazard = s.hazard || (id >= 0 && id < static_cast<int>(a.pieces.size()) && a.pieces[static_cast<size_t>(id)].hazard);
        steps.push_back(std::move(s));
    }
    // Orden a mano
    if (!manualOrder.empty()) {
        std::vector<PlanStep> m, rest;
        for (const auto &k : manualOrder)
            for (auto &s : steps)
                if (s.key == k && !s.key.empty()) {
                    m.push_back(s);
                    s.key.clear();   // (ya puesto)
                }
        for (auto &s : steps)
            if (!s.key.empty())
                rest.push_back(s);
        // las claves borradas arriba: recuperarlas de m
        steps = m;
        steps.insert(steps.end(), rest.begin(), rest.end());
    }
    // Comprobaciones
    for (size_t i = 0; i < steps.size(); ++i) {
        auto &s = steps[i];
        if (s.g.kind == OpKind::Through)
            for (size_t j = i + 1; j < steps.size(); ++j)
                if (steps[j].g.section == s.g.section && steps[j].g.kind != OpKind::Through) {
                    s.issue = "Atraviesa la placa antes de otra operación de la misma sección (la pieza puede soltarse)";
                    break;
                }
        if (s.hazard)
            for (size_t j = i + 1; j < steps.size(); ++j)
                if (steps[j].g.section != s.g.section) {
                    s.issue = "Pasa por un fiducial y después aún hay que medir otra sección: tiene que ir al final";
                    s.critical = true;
                    break;
                }
    }
    return steps;
}

int placementsOf(const std::vector<PlanStep> &steps)
{
    int n = 0, last = -1;
    for (const auto &s : steps)
        if (s.g.section != last) {
            ++n;
            last = s.g.section;
        }
    return n;
}

namespace {
/// Solo la alineación de una sección (no su rectángulo ni si está cortada).
void copyAlignment(const Section &from, Section &to)
{
    to.fiducials = from.fiducials;
    to.fit = from.fit;
    to.fitSource = from.fitSource;
    to.wcoX = from.wcoX, to.wcoY = from.wcoY, to.wcoKnown = from.wcoKnown;
}

bool sameFit(const RigidFit &a, const RigidFit &b)
{
    return a.ok == b.ok && std::fabs(a.t.angleRad - b.t.angleRad) < 1e-12 && std::fabs(a.t.tx - b.t.tx) < 1e-9
           && std::fabs(a.t.ty - b.t.ty) < 1e-9;
}
} // namespace

bool assignLastMeasurement(SectionPlan &plan, int target, std::string *why)
{
    auto no = [&](const std::string &m) {
        if (why)
            *why = m;
        return false;
    };
    const int n = static_cast<int>(plan.sections.size());
    const int from = plan.lastFitSection;
    if (!plan.lastFit.ok || from < 0 || from >= n)
        return no("No hay ninguna medición de fiduciales que asignar");
    if (target < 0 || target >= n)
        return no("Elija la sección a la que asignar la medición");
    if (target == from)
        return no("La medición ya es de la sección " + std::to_string(target + 1));
    Section measured;
    measured.fiducials = plan.lastFiducials;
    measured.fit = plan.lastFit;
    // (marcados con el láser: se conserva, el corte de láser lo tiene en cuenta)
    const bool laser = plan.lastFitSource.find("(láser)") != std::string::npos;
    measured.fitSource = laser ? "fiduciales (láser)" : "fiduciales";
    measured.wcoX = plan.lastWcoX, measured.wcoY = plan.lastWcoY, measured.wcoKnown = plan.lastWcoKnown;
    Section &src = plan.sections[static_cast<size_t>(from)];
    Section &dst = plan.sections[static_cast<size_t>(target)];
    const Section dstBefore = dst;
    // La de origen vuelve a como estaba (si todavía tiene esta medición)
    if (sameFit(src.fit, plan.lastFit))
        copyAlignment(plan.lastFitPrevious, src);
    copyAlignment(measured, dst);
    plan.lastFitPrevious = dstBefore;
    plan.lastFitSection = target;
    plan.lastFitSource = (laser ? "fiduciales (láser) de la sección " : "fiduciales de la sección ") + std::to_string(target + 1);
    return true;
}

} // namespace adza::calib
