// SPDX-License-Identifier: MIT
#include "Toolpath.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace adza::cam {

double Toolpath::maxDepth() const
{
    double d = 0;
    for (const auto &c : chains)
        for (const auto &p : c.pts)
            d = std::max(d, -p.z);
    for (const auto &h : drills)
        d = std::max(d, h.depth);
    return d;
}

geo::BBox Toolpath::bounds() const
{
    geo::BBox b;
    for (const auto &c : chains)
        for (const auto &p : c.pts)
            b.extend(geo::Point(p.x, p.y));
    for (const auto &h : drills)
        b.extend(h.pos);
    return b;
}

double sweptRadius(const tools::Tool &t, double depth)
{
    return t.effectiveWidthAt(depth) / 2.0;
}

geo::Paths sweptArea(const Toolpath &tp, double tol)
{
    std::vector<geo::Paths> parts;
    for (const auto &c : tp.chains) {
        for (size_t i = 1; i < c.pts.size(); ++i) {
            const auto &a = c.pts[i - 1], &b = c.pts[i];
            const double r = sweptRadius(tp.tool, std::max(-a.z, -b.z));
            if (r > 0)
                parts.push_back({geo::stadium(geo::Point(a.x, a.y), geo::Point(b.x, b.y), r, tol)});
        }
        if (c.closed && c.pts.size() > 2) {
            const auto &a = c.pts.back(), &b = c.pts.front();
            const double r = sweptRadius(tp.tool, std::max(-a.z, -b.z));
            if (r > 0)
                parts.push_back({geo::stadium(geo::Point(a.x, a.y), geo::Point(b.x, b.y), r, tol)});
        }
    }
    for (const auto &h : tp.drills) {
        const double r = tp.tool.diameter / 2;
        if (r > 0)
            parts.push_back({geo::circle(h.pos, r, tol)});
    }
    return geo::uniteMany(std::move(parts));
}

ToolpathStats computeStats(const Toolpath &tp, double safeZ, double rapidFeed)
{
    ToolpathStats s;
    const bool laser = tp.tool.type == tools::ToolType::Laser;
    const double feedXY = std::max(1.0, tp.tool.feedXY);
    const double feedZ = std::max(1.0, laser ? tp.tool.feedXY : tp.tool.feedZ);
    rapidFeed = std::max(1.0, rapidFeed);
    double minutes = 0;
    geo::Point cur(0., 0.);
    bool first = true;
    for (const auto &c : tp.chains) {
        if (c.pts.empty())
            continue;
        const geo::Point start(c.pts.front().x, c.pts.front().y);
        if (!first)
            s.rapidLength += std::hypot(start.x - cur.x, start.y - cur.y);
        first = false;
        double len = 0;
        for (size_t i = 1; i < c.pts.size(); ++i)
            len += std::hypot(c.pts[i].x - c.pts[i - 1].x, c.pts[i].y - c.pts[i - 1].y);
        if (c.closed && c.pts.size() > 2)
            len += std::hypot(c.pts.front().x - c.pts.back().x, c.pts.front().y - c.pts.back().y);
        s.cutLength += len;
        minutes += len / feedXY;
        if (!laser) {
            ++s.plunges;
            minutes += (safeZ - c.pts.front().z) / feedZ + safeZ / rapidFeed;
        }
        const auto &last = c.closed ? c.pts.front() : c.pts.back();
        cur = geo::Point(last.x, last.y);
    }
    for (const auto &h : tp.drills) {
        if (!first)
            s.rapidLength += std::hypot(h.pos.x - cur.x, h.pos.y - cur.y);
        first = false;
        cur = h.pos;
        ++s.drillCount;
        minutes += (safeZ + h.depth) / feedZ + (safeZ + h.depth) / rapidFeed;
    }
    minutes += s.rapidLength / rapidFeed;
    const int rep = std::max(1, tp.repeat);
    s.cutLength *= rep;
    s.rapidLength *= rep;
    s.estimatedSeconds = minutes * 60.0 * rep;
    return s;
}

namespace {

/// Punto de un lazo más cercano a `q`: segmento i→i+1 (con vuelta al principio) y posición t∈[0,1].
struct LoopNear {
    double d = std::numeric_limits<double>::max();
    size_t seg = 0;
    double t = 0;
};

LoopNear nearestOnLoop(const std::vector<Point3> &pts, size_t n, geo::Point q)
{
    LoopNear best;
    for (size_t i = 0; i < n; ++i) {
        const Point3 &a = pts[i], &b = pts[(i + 1) % n];
        const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
        double t = l2 > 1e-18 ? ((q.x - a.x) * dx + (q.y - a.y) * dy) / l2 : 0.0;
        t = std::clamp(t, 0.0, 1.0);
        const double d = std::hypot(a.x + t * dx - q.x, a.y + t * dy - q.y);
        if (d < best.d)
            best = {d, i, t};
    }
    return best;
}

/// Vértices del lazo de una cadena cerrada o de una cadena `loopLevels` (0 si no es un lazo).
size_t loopVertexCount(const CutChain &c)
{
    if (c.closed)
        return c.pts.size();
    if (c.loopLevels > 0 && c.pts.size() % static_cast<size_t>(c.loopLevels) == 0)
        return c.pts.size() / static_cast<size_t>(c.loopLevels) - 1;
    return 0;
}

/// Reordena el lazo para empezar en el punto indicado (se inserta un vértice sobre el segmento si hace falta).
void startLoopAt(CutChain &c, size_t n, const LoopNear &nr)
{
    const std::vector<Point3> v(c.pts.begin(), c.pts.begin() + static_cast<long>(n));
    const Point3 &a = v[nr.seg], &b = v[(nr.seg + 1) % n];
    std::vector<Point3> r;
    r.reserve(n + 1);
    size_t first = nr.seg;
    if (nr.t > 1 - 1e-6) {
        first = (nr.seg + 1) % n;
    } else if (nr.t >= 1e-6) {
        r.push_back({a.x + nr.t * (b.x - a.x), a.y + nr.t * (b.y - a.y), a.z + nr.t * (b.z - a.z)});
        first = (nr.seg + 1) % n;
    }
    for (size_t k = 0; k < n; ++k)
        r.push_back(v[(first + k) % n]);
    if (c.closed) {
        c.pts = std::move(r);
        return;
    }
    // Lazo apilado por niveles: se rehace con las mismas profundidades
    const size_t stride = n + 1;
    std::vector<double> zs;
    for (int l = 0; l < c.loopLevels; ++l)
        zs.push_back(c.pts[static_cast<size_t>(l) * stride].z);
    c.pts.clear();
    for (double z : zs) {
        for (const auto &q : r)
            c.pts.push_back({q.x, q.y, z});
        c.pts.push_back({r.front().x, r.front().y, z});
    }
}

} // namespace

void orderChains(std::vector<CutChain> &chains, geo::Point start)
{
    // Vecino más cercano con distancias exactas. Una cadena cerrada (o un lazo
    // apilado por niveles) se puede empezar por cualquier punto de su contorno, así
    // que cuenta la distancia al contorno y se entra por el punto más próximo; el
    // resto, por el extremo más cercano. La caja de cada cadena da una cota barata
    // para no medir las que no pueden ganar.
    std::vector<geo::BBox> box(chains.size());
    for (size_t i = 0; i < chains.size(); ++i)
        for (const auto &p : chains[i].pts)
            box[i].extend(geo::Point(p.x, p.y));
    auto boxDist = [](const geo::BBox &b, const geo::Point &p) {
        const double dx = std::max({b.minX - p.x, 0.0, p.x - b.maxX});
        const double dy = std::max({b.minY - p.y, 0.0, p.y - b.maxY});
        return std::hypot(dx, dy);
    };
    std::vector<CutChain> out;
    out.reserve(chains.size());
    std::vector<bool> used(chains.size(), false);
    geo::Point cur = start;
    for (size_t n = 0; n < chains.size(); ++n) {
        double best = std::numeric_limits<double>::max();
        size_t bi = chains.size();
        bool reverse = false;
        for (size_t i = 0; i < chains.size(); ++i) {
            if (used[i] || chains[i].pts.empty())
                continue;
            const auto &c = chains[i];
            if (const size_t lv = loopVertexCount(c)) {
                if (boxDist(box[i], cur) >= best)
                    continue;
                const double d = nearestOnLoop(c.pts, lv, cur).d;
                if (d < best) {
                    best = d;
                    bi = i;
                    reverse = false;
                }
            } else {
                const double d0 = std::hypot(c.pts.front().x - cur.x, c.pts.front().y - cur.y);
                const double d1 = std::hypot(c.pts.back().x - cur.x, c.pts.back().y - cur.y);
                if (d0 < best) {
                    best = d0;
                    bi = i;
                    reverse = false;
                }
                if (d1 < best) {
                    best = d1;
                    bi = i;
                    reverse = true;
                }
            }
        }
        if (bi == chains.size())
            break;
        used[bi] = true;
        CutChain c = std::move(chains[bi]);
        if (const size_t lv = loopVertexCount(c))
            startLoopAt(c, lv, nearestOnLoop(c.pts, lv, cur));
        else if (reverse)
            std::reverse(c.pts.begin(), c.pts.end());
        const auto &last = c.closed ? c.pts.front() : c.pts.back();
        cur = geo::Point(last.x, last.y);
        out.push_back(std::move(c));
    }
    chains = std::move(out);
}

void orderDrills(std::vector<DrillHole> &holes, geo::Point start)
{
    std::vector<DrillHole> out;
    out.reserve(holes.size());
    std::vector<bool> used(holes.size(), false);
    geo::Point cur = start;
    for (size_t n = 0; n < holes.size(); ++n) {
        double best = std::numeric_limits<double>::max();
        size_t bi = 0;
        for (size_t i = 0; i < holes.size(); ++i) {
            if (used[i])
                continue;
            const double d = std::hypot(holes[i].pos.x - cur.x, holes[i].pos.y - cur.y);
            if (d < best) {
                best = d;
                bi = i;
            }
        }
        used[bi] = true;
        cur = holes[bi].pos;
        out.push_back(holes[bi]);
    }
    holes = std::move(out);
}


int linkChains(Toolpath &tp, const LinkParams &p)
{
    if (tp.chains.size() < 2 || !tp.tool.isMechanical())
        return 0;
    const double fxy = std::max(1.0, tp.tool.feedXY), fz = std::max(1.0, tp.tool.feedZ);
    const double rxy = std::max(1.0, p.rapidXY), rz = std::max(1.0, p.rapidZ);
    const double tol = std::max(1e-3, p.arcTolerance);
    // Material retirado hasta cada profundidad (se calcula al pedirlo)
    const std::vector<CutChain> orig = tp.chains;   // las cadenas se mueven al unirlas
    std::vector<std::pair<double, geo::Paths>> removed;
    auto removedAt = [&](double depth) -> const geo::Paths & {
        for (const auto &r : removed)
            if (std::fabs(r.first - depth) < 1e-6)
                return r.second;
        std::vector<geo::Paths> parts;
        for (const auto &c : orig) {
            const size_t n = c.pts.size();
            for (size_t i = 0; i + 1 < n + (c.closed && n > 2 ? 1 : 0); ++i) {
                const auto &a = c.pts[i], &b = c.pts[(i + 1) % n];
                if (std::min(-a.z, -b.z) < depth - 1e-6)
                    continue;                       // este tramo no llega tan hondo
                const double r = sweptRadius(tp.tool, std::min(-a.z, -b.z));
                if (r > 0)
                    parts.push_back({geo::stadium(geo::Point(a.x, a.y), geo::Point(b.x, b.y), r, tol)});
            }
        }
        geo::Paths u = geo::uniteMany(std::move(parts));
        // Holgura numérica: las uniones y los arcos se aproximan por cuerdas
        u = geo::offsetRound(u, tol, tol);
        removed.push_back({depth, std::move(u)});
        return removed.back().second;
    };
    std::vector<CutChain> out;
    out.reserve(tp.chains.size());
    int links = 0;
    for (auto &c : tp.chains) {
        if (c.pts.empty())
            continue;
        if (out.empty()) {
            out.push_back(std::move(c));
            continue;
        }
        CutChain &prev = out.back();
        const Point3 end = prev.closed && prev.pts.size() > 2 ? prev.pts.front() : prev.pts.back();
        const Point3 &start = c.pts.front();
        const double L = std::hypot(start.x - end.x, start.y - end.y);
        // El enlace va a la profundidad del final del tramo anterior (o del
        // principio del siguiente si este es más hondo: se baja al llegar)
        const double zLink = std::max(end.z, start.z);
        const double depth = -zLink;
        bool ok = depth > 1e-9;
        if (ok) {
            // Tiempo de subir, desplazarse y bajar frente a seguir cortando
            const double travel = std::max(p.travelZ, 0.0);
            const double clear = std::min(p.plungeClearance, travel);
            const double lift = (travel - end.z) / rz + L / rxy + (travel - clear) / rz + (clear - start.z) / fz;
            const double stay = L / fxy + std::max(0.0, zLink - start.z) / fz;
            ok = stay <= lift;
        }
        if (ok && L > 1e-9) {
            const double r = sweptRadius(tp.tool, depth);
            const geo::Paths link = {geo::stadium(geo::Point(end.x, end.y), geo::Point(start.x, start.y), r, tol)};
            const geo::Paths outside = geo::subtract(link, removedAt(depth));
            ok = std::fabs(geo::area(outside)) < 1e-4;
        }
        if (!ok) {
            out.push_back(std::move(c));
            continue;
        }
        // Une: cierra el lazo anterior, va al principio del siguiente a la misma
        // profundidad y continúa con él
        if (prev.closed && prev.pts.size() > 2)
            prev.pts.push_back(prev.pts.front());
        prev.closed = false;
        if (std::fabs(start.z - zLink) > 1e-9)
            prev.pts.push_back({start.x, start.y, zLink});
        const bool closed = c.closed && c.pts.size() > 2;
        prev.pts.insert(prev.pts.end(), c.pts.begin(), c.pts.end());
        if (closed)
            prev.pts.push_back(c.pts.front());
        ++links;
    }
    tp.chains = std::move(out);
    return links;
}

} // namespace adza::cam
