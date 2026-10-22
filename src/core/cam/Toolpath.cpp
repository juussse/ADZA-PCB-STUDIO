// SPDX-License-Identifier: MIT
#include "Toolpath.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <queue>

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


namespace {

/// Minutos de un movimiento de `d` mm a `feed` mm/min con aceleración `accel` mm/s² (arranca y frena).
double moveMinutes(double d, double feed, double accel)
{
    if (d <= 0 || feed <= 0)
        return 0;
    const double v = feed / 60.0;
    double t;
    if (accel <= 0)
        t = d / v;
    else if (d >= v * v / accel)
        t = d / v + v / accel;
    else
        t = 2 * std::sqrt(d / accel);
    return t / 60.0;
}

} // namespace

std::vector<geo::Point> routeInside(const geo::Point &a, const geo::Point &b, const geo::Paths &allowed, double r,
                                    double maxLen, double tol)
{
    const double L = std::hypot(b.x - a.x, b.y - a.y);
    if (maxLen <= L || allowed.empty())
        return {};
    // Ventana: cualquier camino de longitud ≤ maxLen está en la elipse de focos a y b
    const double margin = (maxLen - L) / 2 + r + tol;
    geo::BBox w;
    w.extend(a);
    w.extend(b);
    w.minX -= margin, w.minY -= margin, w.maxX += margin, w.maxY += margin;
    double cell = std::max(0.01, r / 3);
    int nx = 0, ny = 0;
    for (;;) {
        nx = std::max(1, static_cast<int>(std::ceil((w.maxX - w.minX) / cell)));
        ny = std::max(1, static_cast<int>(std::ceil((w.maxY - w.minY) / cell)));
        if (static_cast<long long>(nx) * ny <= 250000)
            break;
        cell *= 1.5;
    }
    const geo::Paths box = {geo::Path{geo::Point(w.minX, w.minY), geo::Point(w.maxX, w.minY), geo::Point(w.maxX, w.maxY),
                                      geo::Point(w.minX, w.maxY)}};
    const geo::Paths local = geo::intersect(allowed, box);
    if (local.empty())
        return {};
    // Centros válidos: la herramienta entera dentro de lo permitido
    const geo::Paths centers = geo::offsetRound(local, -r, tol);
    if (centers.empty())
        return {};
    // Rejilla: celda libre si su centro es un centro válido (relleno por filas, par-impar)
    std::vector<uint8_t> freeCell(static_cast<size_t>(nx) * ny, 0);
    std::vector<double> xs;
    for (int j = 0; j < ny; ++j) {
        const double yc = w.minY + (j + 0.5) * cell;
        xs.clear();
        for (const auto &path : centers) {
            const size_t n = path.size();
            for (size_t k = 0; k < n; ++k) {
                const auto &p = path[k], &q = path[(k + 1) % n];
                if ((p.y <= yc) != (q.y <= yc))
                    xs.push_back(p.x + (yc - p.y) * (q.x - p.x) / (q.y - p.y));
            }
        }
        std::sort(xs.begin(), xs.end());
        for (size_t k = 0; k + 1 < xs.size(); k += 2) {
            const int i0 = std::max(0, static_cast<int>(std::ceil((xs[k] - w.minX) / cell - 0.5)));
            const int i1 = std::min(nx - 1, static_cast<int>(std::floor((xs[k + 1] - w.minX) / cell - 0.5)));
            for (int i = i0; i <= i1; ++i)
                freeCell[static_cast<size_t>(j) * nx + i] = 1;
        }
    }
    auto centerOf = [&](int idx) {
        return geo::Point(w.minX + (idx % nx + 0.5) * cell, w.minY + (idx / nx + 0.5) * cell);
    };
    // Celda libre más cercana a un punto (puede caer justo en el borde de lo permitido)
    auto nearestFree = [&](const geo::Point &p) {
        const int ci = static_cast<int>(std::floor((p.x - w.minX) / cell));
        const int cj = static_cast<int>(std::floor((p.y - w.minY) / cell));
        int best = -1;
        double bd = std::numeric_limits<double>::max();
        for (int dj = -3; dj <= 3; ++dj)
            for (int di = -3; di <= 3; ++di) {
                const int i = ci + di, j = cj + dj;
                if (i < 0 || j < 0 || i >= nx || j >= ny || !freeCell[static_cast<size_t>(j) * nx + i])
                    continue;
                const geo::Point q = centerOf(j * nx + i);
                const double d = std::hypot(q.x - p.x, q.y - p.y);
                if (d < bd) {
                    bd = d;
                    best = j * nx + i;
                }
            }
        return best;
    };
    const int s0 = nearestFree(a), g0 = nearestFree(b);
    if (s0 < 0 || g0 < 0)
        return {};
    // A* con 8 vecinos; se poda lo que no puede quedar por debajo de maxLen
    const geo::Point gp = centerOf(g0), sp = centerOf(s0);
    const double extra = std::hypot(sp.x - a.x, sp.y - a.y) + std::hypot(gp.x - b.x, gp.y - b.y);
    std::vector<float> g(freeCell.size(), std::numeric_limits<float>::max());
    std::vector<int> parent(freeCell.size(), -1);
    using Node = std::pair<float, int>;
    std::priority_queue<Node, std::vector<Node>, std::greater<Node>> open;
    auto h = [&](int idx) {
        const geo::Point q = centerOf(idx);
        return static_cast<float>(std::hypot(q.x - gp.x, q.y - gp.y));
    };
    g[static_cast<size_t>(s0)] = 0;
    open.push({h(s0), s0});
    const int di[8] = {1, -1, 0, 0, 1, 1, -1, -1}, dj[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    const float cost[8] = {1, 1, 1, 1, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f};
    bool found = false;
    while (!open.empty()) {
        const auto [f, idx] = open.top();
        open.pop();
        if (idx == g0) {
            found = true;
            break;
        }
        if (f > g[static_cast<size_t>(idx)] + h(idx) + 1e-4f)
            continue;   // entrada antigua
        const int i = idx % nx, j = idx / nx;
        for (int k = 0; k < 8; ++k) {
            const int ni = i + di[k], nj = j + dj[k];
            if (ni < 0 || nj < 0 || ni >= nx || nj >= ny)
                continue;
            const int nidx = nj * nx + ni;
            if (!freeCell[static_cast<size_t>(nidx)])
                continue;
            const float ng = g[static_cast<size_t>(idx)] + cost[k] * static_cast<float>(cell);
            if (ng >= g[static_cast<size_t>(nidx)] || ng + h(nidx) + extra > maxLen)
                continue;
            g[static_cast<size_t>(nidx)] = ng;
            parent[static_cast<size_t>(nidx)] = idx;
            open.push({ng + h(nidx), nidx});
        }
    }
    if (!found)
        return {};
    std::vector<geo::Point> poly;
    for (int idx = g0; idx >= 0; idx = parent[static_cast<size_t>(idx)])
        poly.push_back(centerOf(idx));
    poly.push_back(a);
    std::reverse(poly.begin(), poly.end());
    poly.push_back(b);
    // Suavizado: del punto actual al más lejano que se pueda alcanzar en recto. Cada tramo se
    // comprueba con la geometría exacta (la rejilla solo guía).
    auto straight = [&](const geo::Point &p, const geo::Point &q) {
        const geo::Paths sw = {geo::stadium(p, q, r, tol)};
        return std::fabs(geo::area(geo::subtract(sw, local))) < 1e-4;
    };
    std::vector<geo::Point> out{poly.front()};
    size_t i = 0;
    while (i + 1 < poly.size()) {
        size_t j = poly.size() - 1;
        bool ok = false;
        for (;;) {
            if (straight(poly[i], poly[j])) {
                ok = true;
                break;
            }
            if (j == i + 1)
                break;
            j = i + (j - i) / 2;
        }
        if (!ok)
            return {};
        out.push_back(poly[j]);
        i = j;
    }
    double len = 0;
    for (size_t k = 1; k < out.size(); ++k)
        len += std::hypot(out[k].x - out[k - 1].x, out[k].y - out[k - 1].y);
    if (len > maxLen)
        return {};
    return out;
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
        std::vector<geo::Point> route;   // puntos intermedios del enlace (vacío = recto)
        if (ok) {
            // Tiempo de subir, desplazarse y bajar (cada tramo arranca y frena) frente a seguir cortando
            const double travel = std::max(p.travelZ, 0.0);
            const double clear = std::min(p.plungeClearance, travel);
            const double lift = moveMinutes(travel - end.z, rz, p.accelZ) + moveMinutes(L, rxy, p.accelXY)
                                + moveMinutes(travel - clear, rz, p.accelZ) + moveMinutes(clear - start.z, fz, p.accelZ);
            const double budget = lift * std::max(1.0, p.preferDown);
            const double dz = std::max(0.0, zLink - start.z) / fz;
            const double r = sweptRadius(tp.tool, depth);
            ok = L / fxy + dz <= budget;
            if (ok && L > 1e-9) {
                const geo::Paths link = {geo::stadium(geo::Point(end.x, end.y), geo::Point(start.x, start.y), r, tol)};
                const geo::Paths outside = geo::subtract(link, removedAt(depth));
                ok = std::fabs(geo::area(outside)) < 1e-4;
            }
            if (!ok && p.route && L > 1e-9) {
                // En recto toca algo que debe quedar: rodeo por lo retirado, si compensa
                const double maxLen = (budget - dz) * fxy;
                if (maxLen > L) {
                    auto path = routeInside(geo::Point(end.x, end.y), geo::Point(start.x, start.y), removedAt(depth), r,
                                            maxLen, tol);
                    if (path.size() >= 2) {
                        route.assign(path.begin() + 1, path.end() - 1);
                        ok = true;
                    }
                }
            }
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
        for (const auto &q : route)
            prev.pts.push_back({q.x, q.y, zLink});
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
