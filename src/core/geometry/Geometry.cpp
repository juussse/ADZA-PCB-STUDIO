// SPDX-License-Identifier: MIT
#include "Geometry.h"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <cmath>
#include <stdexcept>

namespace adza::geo {

using namespace Clipper2Lib;

void BBox::extend(const Point &p)
{
    if (!valid) {
        minX = maxX = p.x;
        minY = maxY = p.y;
        valid = true;
        return;
    }
    minX = std::min(minX, p.x);
    maxX = std::max(maxX, p.x);
    minY = std::min(minY, p.y);
    maxY = std::max(maxY, p.y);
}

void BBox::extend(const BBox &o)
{
    if (!o.valid)
        return;
    extend(Point(o.minX, o.minY));
    extend(Point(o.maxX, o.maxY));
}

BBox bounds(const Path &path)
{
    BBox b;
    for (const auto &p : path)
        b.extend(p);
    return b;
}

BBox bounds(const Paths &paths)
{
    BBox b;
    for (const auto &p : paths)
        for (const auto &q : p)
            b.extend(q);
    return b;
}

double area(const Paths &paths)
{
    return Clipper2Lib::Area(paths);
}

Paths unite(const Paths &subjects)
{
    if (subjects.empty())
        return {};
    return Union(subjects, FillRule::NonZero, kClipperPrecision);
}

Paths unite(const Paths &a, const Paths &b)
{
    if (a.empty())
        return unite(b);
    if (b.empty())
        return unite(a);
    return Union(a, b, FillRule::NonZero, kClipperPrecision);
}

namespace {
uint64_t mortonInterleave(uint32_t x, uint32_t y)
{
    auto spread = [](uint64_t v) {
        v = (v | (v << 16)) & 0x0000FFFF0000FFFFull;
        v = (v | (v << 8)) & 0x00FF00FF00FF00FFull;
        v = (v | (v << 4)) & 0x0F0F0F0F0F0F0F0Full;
        v = (v | (v << 2)) & 0x3333333333333333ull;
        v = (v | (v << 1)) & 0x5555555555555555ull;
        return v;
    };
    return spread(x) | (spread(y) << 1);
}
} // namespace

Paths uniteMany(std::vector<Paths> items)
{
    items.erase(std::remove_if(items.begin(), items.end(), [](const Paths &p) { return p.empty(); }),
                items.end());
    if (items.empty())
        return {};
    if (items.size() == 1)
        return unite(items[0]);

    // 1) Ordenar por la posición (código de Morton del centro de la caja).
    BBox all;
    std::vector<std::pair<uint64_t, size_t>> keys(items.size());
    std::vector<Point> centers(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        BBox b = bounds(items[i]);
        centers[i] = Point((b.minX + b.maxX) / 2, (b.minY + b.maxY) / 2);
        all.extend(b);
    }
    const double w = std::max(all.width(), 1e-9), h = std::max(all.height(), 1e-9);
    for (size_t i = 0; i < items.size(); ++i) {
        auto qx = static_cast<uint32_t>((centers[i].x - all.minX) / w * 65535.0);
        auto qy = static_cast<uint32_t>((centers[i].y - all.minY) / h * 65535.0);
        keys[i] = {mortonInterleave(qx, qy), i};
    }
    std::sort(keys.begin(), keys.end());

    // 2) Unir bloques pequeños y vecinos.
    // Medido con placas reales (gerbv/example): bloques de 128 y una única
    // unión final es 2-4 veces más rápido que una fusión por pares.
    constexpr size_t kChunk = 128;
    std::vector<Paths> level;
    for (size_t s = 0; s < keys.size(); s += kChunk) {
        Paths chunk;
        for (size_t k = s; k < std::min(keys.size(), s + kChunk); ++k) {
            auto &src = items[keys[k].second];
            chunk.insert(chunk.end(), std::make_move_iterator(src.begin()), std::make_move_iterator(src.end()));
        }
        level.push_back(unite(chunk));
    }
    // 3) Unión final de los bloques ya simplificados (sin aristas interiores).
    if (level.size() == 1)
        return std::move(level.front());
    Paths merged;
    for (auto &l : level)
        merged.insert(merged.end(), std::make_move_iterator(l.begin()), std::make_move_iterator(l.end()));
    return unite(merged);
}

Paths subtract(const Paths &subjects, const Paths &clips)
{
    if (subjects.empty())
        return {};
    if (clips.empty())
        return subjects;
    return Difference(subjects, clips, FillRule::NonZero, kClipperPrecision);
}

Paths intersect(const Paths &subjects, const Paths &clips)
{
    if (subjects.empty() || clips.empty())
        return {};
    return Intersect(subjects, clips, FillRule::NonZero, kClipperPrecision);
}

Paths inflateOpenRound(const Paths &lines, double radius, double arcTolerance)
{
    if (lines.empty() || radius <= 0)
        return {};
    return InflatePaths(lines, radius, JoinType::Round, EndType::Round, 2.0,
                        kClipperPrecision, arcTolerance);
}

Paths offsetRound(const Paths &closed, double delta, double arcTolerance)
{
    if (closed.empty())
        return {};
    if (delta == 0.0)
        return unite(closed);
    return InflatePaths(closed, delta, JoinType::Round, EndType::Polygon, 2.0,
                        kClipperPrecision, arcTolerance);
}

int arcSegments(double r, double sweepRad, double tol)
{
    r = std::fabs(r);
    sweepRad = std::fabs(sweepRad);
    if (r <= tol || sweepRad <= 0)
        return 1;
    // Ángulo máximo por segmento para que la flecha (sagitta) <= tol.
    const double step = 2.0 * std::acos(std::max(-1.0, 1.0 - tol / r));
    int n = static_cast<int>(std::ceil(sweepRad / step));
    return std::clamp(n, 1, 100000);
}

Path arcPoints(const Point &center, double r, double startRad, double sweepRad, double tol)
{
    int n = arcSegments(r, sweepRad, tol);
    Path out;
    out.reserve(static_cast<size_t>(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const double t = startRad + sweepRad * static_cast<double>(i) / n;
        out.emplace_back(center.x + r * std::cos(t), center.y + r * std::sin(t));
    }
    return out;
}

Path circle(const Point &center, double radius, double tol)
{
    int n = std::max(8, arcSegments(radius, 2 * kPi, tol));
    Path out;
    out.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const double t = 2 * kPi * i / n;
        out.emplace_back(center.x + radius * std::cos(t), center.y + radius * std::sin(t));
    }
    return out;
}

Path rectangle(const Point &c, double w, double h)
{
    const double hw = w / 2, hh = h / 2;
    return {Point(c.x - hw, c.y - hh), Point(c.x + hw, c.y - hh),
            Point(c.x + hw, c.y + hh), Point(c.x - hw, c.y + hh)};
}

Path obround(const Point &c, double w, double h, double tol)
{
    if (std::fabs(w - h) < 1e-12)
        return circle(c, w / 2, tol);
    Path out;
    if (w > h) {
        const double r = h / 2, dx = w / 2 - r;
        Path right = arcPoints(Point(c.x + dx, c.y), r, -kPi / 2, kPi, tol);
        Path left = arcPoints(Point(c.x - dx, c.y), r, kPi / 2, kPi, tol);
        out.insert(out.end(), right.begin(), right.end());
        out.insert(out.end(), left.begin(), left.end());
    } else {
        const double r = w / 2, dy = h / 2 - r;
        Path top = arcPoints(Point(c.x, c.y + dy), r, 0, kPi, tol);
        Path bottom = arcPoints(Point(c.x, c.y - dy), r, kPi, kPi, tol);
        out.insert(out.end(), top.begin(), top.end());
        out.insert(out.end(), bottom.begin(), bottom.end());
    }
    return out;
}

Path stadium(const Point &a, const Point &b, double r, double tol)
{
    const double dx = b.x - a.x, dy = b.y - a.y;
    const double len = std::hypot(dx, dy);
    if (len < 1e-12)
        return circle(a, r, tol);
    const double ang = std::atan2(dy, dx);
    // Semicírculo en b (de -90° a +90° respecto a la dirección) y en a.
    Path out = arcPoints(b, r, ang - kPi / 2, kPi, tol);
    Path back = arcPoints(a, r, ang + kPi / 2, kPi, tol);
    out.insert(out.end(), back.begin(), back.end());
    return out;
}

namespace {
void collectIslands(const PolyPathD &node, std::vector<Paths> &out)
{
    for (const auto &child : node) {
        // child es un contorno exterior; sus hijos son agujeros
        Paths island{child->Polygon()};
        for (const auto &hole : *child) {
            island.push_back(hole->Polygon());
            collectIslands(*hole, out); // islas dentro de los agujeros
        }
        out.push_back(std::move(island));
    }
}
} // namespace

std::vector<Paths> splitIslands(const Paths &region)
{
    std::vector<Paths> out;
    if (region.empty())
        return out;
    ClipperD c(kClipperPrecision);
    c.AddSubject(region);
    PolyTreeD tree;
    c.Execute(ClipType::Union, FillRule::NonZero, tree);
    collectIslands(tree, out);
    return out;
}

Paths clipOpen(const Paths &lines, const Paths &region)
{
    if (lines.empty() || region.empty())
        return {};
    ClipperD c(kClipperPrecision);
    c.AddOpenSubject(lines);
    c.AddClip(region);
    Paths closed, open;
    c.Execute(ClipType::Intersection, FillRule::NonZero, closed, open);
    return open;
}

double length(const Path &p)
{
    double l = 0;
    for (size_t i = 1; i < p.size(); ++i)
        l += std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
    return l;
}

Paths joinIntoLoops(const Paths &polylines, double tol, Paths *openOut)
{
    auto near = [tol](const Point &a, const Point &b) { return std::hypot(a.x - b.x, a.y - b.y) <= tol; };
    std::vector<Path> pool;
    for (const auto &p : polylines)
        if (p.size() >= 2)
            pool.push_back(p);
    std::vector<bool> used(pool.size(), false);
    Paths loops;
    for (size_t i = 0; i < pool.size(); ++i) {
        if (used[i])
            continue;
        used[i] = true;
        Path chain = pool[i];
        bool grew = true;
        while (!near(chain.front(), chain.back()) && grew) {
            grew = false;
            for (size_t j = 0; j < pool.size(); ++j) {
                if (used[j])
                    continue;
                const Path &q = pool[j];
                if (near(chain.back(), q.front())) {
                    chain.insert(chain.end(), q.begin() + 1, q.end());
                } else if (near(chain.back(), q.back())) {
                    chain.insert(chain.end(), q.rbegin() + 1, q.rend());
                } else if (near(chain.front(), q.back())) {
                    chain.insert(chain.begin(), q.begin(), q.end() - 1);
                } else if (near(chain.front(), q.front())) {
                    chain.insert(chain.begin(), q.rbegin(), q.rend() - 1);
                } else {
                    continue;
                }
                used[j] = true;
                grew = true;
            }
        }
        if (chain.size() >= 4 && near(chain.front(), chain.back())) {
            chain.pop_back();
            loops.push_back(std::move(chain));
        } else if (openOut) {
            openOut->push_back(std::move(chain));
        }
    }
    return loops;
}

Path regularPolygon(const Point &c, double outerDiameter, int vertices, double rotationDeg)
{
    Path out;
    if (vertices < 3)
        return out;
    const double r = outerDiameter / 2;
    const double rot = rotationDeg * kPi / 180.0;
    for (int i = 0; i < vertices; ++i) {
        const double t = rot + 2 * kPi * i / vertices;
        out.emplace_back(c.x + r * std::cos(t), c.y + r * std::sin(t));
    }
    return out;
}

Path convexHull(std::vector<Point> pts)
{
    std::sort(pts.begin(), pts.end(), [](const Point &p, const Point &q) {
        return p.x < q.x || (p.x == q.x && p.y < q.y);
    });
    pts.erase(std::unique(pts.begin(), pts.end(),
                          [](const Point &p, const Point &q) { return p.x == q.x && p.y == q.y; }),
              pts.end());
    if (pts.size() < 3)
        return Path(pts.begin(), pts.end());
    auto cross = [](const Point &o, const Point &a, const Point &b) {
        return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
    };
    Path h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0)
            --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0)
            --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    return h;
}

// ---------------------------------------------------------------------------
Transform2D Transform2D::translation(double dx, double dy)
{
    Transform2D t;
    t.tx = dx;
    t.ty = dy;
    return t;
}

Transform2D Transform2D::rotation(double r)
{
    Transform2D t;
    t.a = std::cos(r);
    t.b = -std::sin(r);
    t.c = std::sin(r);
    t.d = std::cos(r);
    return t;
}

Transform2D Transform2D::rotationAbout(double r, const Point &p)
{
    return translation(p.x, p.y) * rotation(r) * translation(-p.x, -p.y);
}

Transform2D Transform2D::scaling(double s)
{
    return scaling(s, s);
}

Transform2D Transform2D::scaling(double sx, double sy)
{
    Transform2D t;
    t.a = sx;
    t.d = sy;
    return t;
}

Transform2D Transform2D::mirrorAboutVertical(double x0)
{
    Transform2D t;
    t.a = -1;
    t.tx = 2 * x0;
    return t;
}

Transform2D Transform2D::mirrorAboutHorizontal(double y0)
{
    Transform2D t;
    t.d = -1;
    t.ty = 2 * y0;
    return t;
}

Transform2D Transform2D::operator*(const Transform2D &o) const
{
    Transform2D r;
    r.a = a * o.a + b * o.c;
    r.b = a * o.b + b * o.d;
    r.c = c * o.a + d * o.c;
    r.d = c * o.b + d * o.d;
    r.tx = a * o.tx + b * o.ty + tx;
    r.ty = c * o.tx + d * o.ty + ty;
    return r;
}

Point Transform2D::apply(const Point &p) const
{
    return Point(a * p.x + b * p.y + tx, c * p.x + d * p.y + ty);
}

Path Transform2D::apply(const Path &p) const
{
    Path out;
    out.reserve(p.size());
    for (const auto &q : p)
        out.push_back(apply(q));
    return out;
}

Paths Transform2D::apply(const Paths &p) const
{
    Paths out;
    out.reserve(p.size());
    for (const auto &q : p)
        out.push_back(apply(q));
    return out;
}

bool Transform2D::isIdentity(double eps) const
{
    return std::fabs(a - 1) < eps && std::fabs(b) < eps && std::fabs(c) < eps
        && std::fabs(d - 1) < eps && std::fabs(tx) < eps && std::fabs(ty) < eps;
}

Transform2D Transform2D::inverse() const
{
    const double det = determinant();
    if (std::fabs(det) < 1e-300)
        throw std::domain_error("Transform2D::inverse: transformación singular");
    Transform2D r;
    r.a = d / det;
    r.b = -b / det;
    r.c = -c / det;
    r.d = a / det;
    r.tx = -(r.a * tx + r.b * ty);
    r.ty = -(r.c * tx + r.d * ty);
    return r;
}

Paths reversed(const Paths &paths)
{
    Paths out = paths;
    for (auto &p : out)
        std::reverse(p.begin(), p.end());
    return out;
}

} // namespace adza::geo
