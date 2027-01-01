// SPDX-License-Identifier: MIT
#include "Calibration.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>

namespace adza::calib {

namespace {
constexpr double kPi = 3.14159265358979323846;

std::string fmt(double v, int dec = 3)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", dec, v);
    std::string s = b;
    for (char &c : s)
        if (c == '.')
            c = ',';
    return s;
}

const char *sideName(board::MachiningSide s) { return s == board::MachiningSide::Top ? "superior" : "inferior"; }
} // namespace

// ---------------------------------------------------------------------------
geo::Point Rigid2D::apply(const geo::Point &p) const
{
    const double c = std::cos(angleRad), s = std::sin(angleRad);
    return {c * p.x - s * p.y + tx, s * p.x + c * p.y + ty};
}

double Rigid2D::angleDeg() const
{
    return angleRad * 180 / kPi;
}

Rigid2D Rigid2D::inverse() const
{
    Rigid2D r;
    r.angleRad = -angleRad;
    const double c = std::cos(-angleRad), s = std::sin(-angleRad);
    r.tx = -(c * tx - s * ty);
    r.ty = -(s * tx + c * ty);
    return r;
}

// ---------------------------------------------------------------------------
// ---------------------------------------------------------------------------
std::vector<std::array<int, 3>> delaunay(const std::vector<geo::Point> &input)
{
    std::vector<std::array<int, 3>> out;
    const int n = static_cast<int>(input.size());
    if (n < 3)
        return out;
    // Escala a [0, 1] y una perturbación mínima y determinista: en una rejilla regular cuatro
    // puntos están siempre en la misma circunferencia y así la triangulación es estable
    double minX = input[0].x, maxX = minX, minY = input[0].y, maxY = minY;
    for (const auto &p : input) {
        minX = std::min(minX, p.x), maxX = std::max(maxX, p.x);
        minY = std::min(minY, p.y), maxY = std::max(maxY, p.y);
    }
    const double span = std::max({maxX - minX, maxY - minY, 1e-9});
    std::vector<geo::Point> p(static_cast<size_t>(n) + 3);
    for (int i = 0; i < n; ++i) {
        const double jx = 1e-9 * ((i * 7919) % 101) / 101.0, jy = 1e-9 * ((i * 104729) % 103) / 103.0;
        p[static_cast<size_t>(i)] = {(input[static_cast<size_t>(i)].x - minX) / span + jx,
                                     (input[static_cast<size_t>(i)].y - minY) / span + jy};
    }
    // Triángulo que lo contiene todo
    p[static_cast<size_t>(n)] = {-10, -10};
    p[static_cast<size_t>(n) + 1] = {11, -10};
    p[static_cast<size_t>(n) + 2] = {0.5, 12.0};
    struct Tri {
        int a, b, c;
        double cx, cy, r2;
    };
    auto make = [&](int a, int b, int c) {
        const auto &A = p[static_cast<size_t>(a)], &B = p[static_cast<size_t>(b)], &C = p[static_cast<size_t>(c)];
        const double d = 2 * (A.x * (B.y - C.y) + B.x * (C.y - A.y) + C.x * (A.y - B.y));
        Tri t{a, b, c, 0, 0, -1};
        if (std::fabs(d) < 1e-300)
            return t;
        const double a2 = A.x * A.x + A.y * A.y, b2 = B.x * B.x + B.y * B.y, c2 = C.x * C.x + C.y * C.y;
        t.cx = (a2 * (B.y - C.y) + b2 * (C.y - A.y) + c2 * (A.y - B.y)) / d;
        t.cy = (a2 * (C.x - B.x) + b2 * (A.x - C.x) + c2 * (B.x - A.x)) / d;
        t.r2 = (A.x - t.cx) * (A.x - t.cx) + (A.y - t.cy) * (A.y - t.cy);
        return t;
    };
    std::vector<Tri> tris = {make(n, n + 1, n + 2)};
    for (int i = 0; i < n; ++i) {
        const auto &q = p[static_cast<size_t>(i)];
        std::map<std::pair<int, int>, int> edges;   // aristas de la cavidad (cuántas veces aparecen)
        std::vector<Tri> keep;
        keep.reserve(tris.size());
        for (const auto &t : tris) {
            const double d2 = (q.x - t.cx) * (q.x - t.cx) + (q.y - t.cy) * (q.y - t.cy);
            if (t.r2 >= 0 && d2 < t.r2) {
                for (auto e : {std::make_pair(t.a, t.b), std::make_pair(t.b, t.c), std::make_pair(t.c, t.a)})
                    ++edges[{std::min(e.first, e.second), std::max(e.first, e.second)}];
            } else {
                keep.push_back(t);
            }
        }
        for (const auto &e : edges)
            if (e.second == 1)
                keep.push_back(make(e.first.first, e.first.second, i));
        tris = std::move(keep);
    }
    for (const auto &t : tris) {
        if (t.a >= n || t.b >= n || t.c >= n)
            continue;
        const auto &A = input[static_cast<size_t>(t.a)], &B = input[static_cast<size_t>(t.b)], &C = input[static_cast<size_t>(t.c)];
        const double area = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
        if (std::fabs(area) < 1e-9 * span * span)
            continue;   // alineados
        out.push_back(area > 0 ? std::array<int, 3>{t.a, t.b, t.c} : std::array<int, 3>{t.a, t.c, t.b});
    }
    return out;
}

bool HeightGrid::scattered() const
{
    return measured() && active.size() == z.size() && std::find(active.begin(), active.end(), 0) != active.end();
}

const ScatterMesh *HeightGrid::mesh() const
{
    if (!scattered())
        return nullptr;
    if (meshCache)
        return meshCache.get();
    auto m = std::make_shared<ScatterMesh>();
    std::vector<geo::Point> pts;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const int k = j * nx + i;
            if (isActive(k) && (valid.empty() || valid[static_cast<size_t>(k)])) {
                m->nodes.push_back(k);
                pts.push_back({x0 + i * dx, y0 + j * dy});
            }
        }
    for (const auto &t : delaunay(pts))
        m->tris.push_back({m->nodes[static_cast<size_t>(t[0])], m->nodes[static_cast<size_t>(t[1])],
                           m->nodes[static_cast<size_t>(t[2])]});
    // Triángulos por celda (por su caja en índices de la rejilla) y aristas del contorno
    m->cells.assign(static_cast<size_t>(std::max(1, (nx - 1) * (ny - 1))), {});
    std::map<std::pair<int, int>, int> edgeCount;
    for (size_t t = 0; t < m->tris.size(); ++t) {
        int i0 = nx, i1 = 0, j0 = ny, j1 = 0;
        for (int v : m->tris[t]) {
            i0 = std::min(i0, v % nx), i1 = std::max(i1, v % nx);
            j0 = std::min(j0, v / nx), j1 = std::max(j1, v / nx);
        }
        for (int j = j0; j < std::max(j0 + 1, j1) && j < ny - 1; ++j)
            for (int i = i0; i < std::max(i0 + 1, i1) && i < nx - 1; ++i)
                m->cells[static_cast<size_t>(j) * (nx - 1) + i].push_back(static_cast<int>(t));
        const auto &tr = m->tris[t];
        for (int e = 0; e < 3; ++e) {
            const int a = tr[static_cast<size_t>(e)], b = tr[static_cast<size_t>((e + 1) % 3)];
            ++edgeCount[{std::min(a, b), std::max(a, b)}];
        }
    }
    for (const auto &e : edgeCount)
        if (e.second == 1)
            m->hull.push_back({e.first.first, e.first.second});
    meshCache = m;
    return m.get();
}

void HeightGrid::prepareScattered()
{
    resetCaches();
    const ScatterMesh *m = mesh();
    if (!m || m->tris.empty())
        return;
    // Los puntos que no entran (desactivados o sin contacto) toman la altura de la malla
    std::vector<char> used(z.size(), 0);
    for (int k : m->nodes)
        used[static_cast<size_t>(k)] = 1;
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i) {
            const size_t k = static_cast<size_t>(j) * nx + i;
            if (!used[k])
                z[k] = interpolateMesh(*m, x0 + i * dx, y0 + j * dy);
        }
}

namespace {
double smoothstep(double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

/// Resuelve A·x = b (n × n) por eliminación con pivote parcial. false si es casi singular.
bool solveLinear(std::vector<double> A, std::vector<double> b, int n, std::vector<double> &x)
{
    double scale = 0;
    for (double v : A)
        scale = std::max(scale, std::fabs(v));
    if (scale <= 0)
        return false;
    for (int col = 0; col < n; ++col) {
        int piv = col;
        for (int r = col + 1; r < n; ++r)
            if (std::fabs(A[static_cast<size_t>(r * n + col)]) > std::fabs(A[static_cast<size_t>(piv * n + col)]))
                piv = r;
        if (std::fabs(A[static_cast<size_t>(piv * n + col)]) < 1e-10 * scale)
            return false;
        if (piv != col) {
            for (int k = 0; k < n; ++k)
                std::swap(A[static_cast<size_t>(col * n + k)], A[static_cast<size_t>(piv * n + k)]);
            std::swap(b[static_cast<size_t>(col)], b[static_cast<size_t>(piv)]);
        }
        for (int r = col + 1; r < n; ++r) {
            const double f = A[static_cast<size_t>(r * n + col)] / A[static_cast<size_t>(col * n + col)];
            for (int k = col; k < n; ++k)
                A[static_cast<size_t>(r * n + k)] -= f * A[static_cast<size_t>(col * n + k)];
            b[static_cast<size_t>(r)] -= f * b[static_cast<size_t>(col)];
        }
    }
    x.assign(static_cast<size_t>(n), 0);
    for (int r = n - 1; r >= 0; --r) {
        double s = b[static_cast<size_t>(r)];
        for (int k = r + 1; k < n; ++k)
            s -= A[static_cast<size_t>(r * n + k)] * x[static_cast<size_t>(k)];
        x[static_cast<size_t>(r)] = s / A[static_cast<size_t>(r * n + r)];
    }
    return true;
}
} // namespace

double SurfaceFit::eval(double x, double y) const
{
    const double u = (x - cx) / s, v = (y - cy) / s;
    return c[0] + c[1] * u + c[2] * v + c[3] * u * u + c[4] * u * v + c[5] * v * v;
}

std::vector<int> HeightGrid::usedNodes() const
{
    std::vector<int> out;
    for (int k = 0; k < nx * ny; ++k)
        if (isActive(k) && (valid.empty() || valid[static_cast<size_t>(k)]))
            out.push_back(k);
    return out;
}

const SurfaceFit &HeightGrid::surfaceFit() const
{
    if (fitCache)
        return *fitCache;
    auto f = std::make_shared<SurfaceFit>();
    const auto nodes = usedNodes();
    if (measured() && nodes.size() >= 3) {
        f->cx = (x0 + x1()) / 2, f->cy = (y0 + y1()) / 2;
        f->s = std::max({x1() - x0, y1() - y0, 1e-9}) / 2;
        // Cuadrática con 6 puntos o más (si no queda determinada, plano)
        for (int terms : {nodes.size() >= 6 ? 6 : 3, 3}) {
            std::vector<double> A(static_cast<size_t>(terms * terms), 0.0), b(static_cast<size_t>(terms), 0.0), x;
            for (int k : nodes) {
                const double u = (x0 + (k % nx) * dx - f->cx) / f->s, v = (y0 + (k / nx) * dy - f->cy) / f->s;
                const double phi[6] = {1, u, v, u * u, u * v, v * v};
                for (int r = 0; r < terms; ++r) {
                    for (int q = 0; q < terms; ++q)
                        A[static_cast<size_t>(r * terms + q)] += phi[r] * phi[q];
                    b[static_cast<size_t>(r)] += phi[r] * z[static_cast<size_t>(k)];
                }
            }
            if (solveLinear(A, b, terms, x)) {
                for (int r = 0; r < terms; ++r)
                    f->c[r] = x[static_cast<size_t>(r)];
                f->ok = true;
                f->quadratic = terms == 6;
                break;
            }
        }
    }
    fitCache = f;
    return *fitCache;
}

double HeightGrid::maxExtension() const
{
    if (!measured())
        return 0;
    double minX = x0, maxX = x1(), minY = y0, maxY = y1();
    if (scattered()) {
        const auto nodes = usedNodes();
        if (!nodes.empty()) {
            minX = minY = 1e300, maxX = maxY = -1e300;
            for (int k : nodes) {
                const double x = x0 + (k % nx) * dx, y = y0 + (k / nx) * dy;
                minX = std::min(minX, x), maxX = std::max(maxX, x), minY = std::min(minY, y), maxY = std::max(maxY, y);
            }
        }
    }
    return std::max(0.0, std::min(20.0, 0.25 * std::min(maxX - minX, maxY - minY)));
}

double HeightGrid::effectiveExtension() const
{
    return std::clamp(extend, 0.0, maxExtension());
}

bool HeightGrid::nearestMeasured(double x, double y, double &qx, double &qy, double &qz) const
{
    const ScatterMesh *m = mesh();
    if (!m || m->tris.empty()) {
        // Rejilla completa: lo medido es su rectángulo
        qx = std::clamp(x, x0, x1());
        qy = std::clamp(y, y0, y1());
        const double u = std::clamp((qx - x0) / dx, 0.0, nx - 1.0), v = std::clamp((qy - y0) / dy, 0.0, ny - 1.0);
        const int i = std::min(static_cast<int>(u), nx - 2), j = std::min(static_cast<int>(v), ny - 2);
        const double fu = u - i, fv = v - j;
        qz = at(i, j) * (1 - fu) * (1 - fv) + at(i + 1, j) * fu * (1 - fv) + at(i, j + 1) * (1 - fu) * fv
             + at(i + 1, j + 1) * fu * fv;
        return qx == x && qy == y;
    }
    auto px = [&](int k) { return x0 + (k % nx) * dx; };
    auto py = [&](int k) { return y0 + (k / nx) * dy; };
    auto zz = [&](int k) { return z[static_cast<size_t>(k)]; };
    if (x >= x0 - 1e-9 && x <= x1() + 1e-9 && y >= y0 - 1e-9 && y <= y1() + 1e-9) {
        const int i = std::clamp(static_cast<int>((x - x0) / dx), 0, nx - 2), j = std::clamp(static_cast<int>((y - y0) / dy), 0, ny - 2);
        const double tol = 1e-9 * (dx + dy);
        for (int t : m->cells[static_cast<size_t>(j) * (nx - 1) + i]) {
            const auto &tr = m->tris[static_cast<size_t>(t)];
            const double ax = px(tr[0]), ay = py(tr[0]), bx = px(tr[1]), by = py(tr[1]), cx = px(tr[2]), cy = py(tr[2]);
            const double d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
            if (std::fabs(d) < 1e-300)
                continue;
            const double l1 = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d;
            const double l2 = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d;
            const double l3 = 1 - l1 - l2;
            if (l1 >= -tol && l2 >= -tol && l3 >= -tol) {
                qx = x, qy = y;
                qz = l1 * zz(tr[0]) + l2 * zz(tr[1]) + l3 * zz(tr[2]);
                return true;
            }
        }
    }
    // Fuera de los puntos medidos: el punto más cercano del contorno de la malla
    double best = 1e300;
    qx = x, qy = y, qz = 0;
    for (const auto &e : m->hull) {
        const double ax = px(e[0]), ay = py(e[0]), bx = px(e[1]), by = py(e[1]);
        const double vx = bx - ax, vy = by - ay, L2 = vx * vx + vy * vy;
        const double t = L2 > 0 ? std::clamp(((x - ax) * vx + (y - ay) * vy) / L2, 0.0, 1.0) : 0.0;
        const double cx = ax + vx * t, cy = ay + vy * t;
        const double d2 = (x - cx) * (x - cx) + (y - cy) * (y - cy);
        if (d2 < best) {
            best = d2;
            qx = cx, qy = cy;
            qz = zz(e[0]) * (1 - t) + zz(e[1]) * t;
        }
    }
    return best < 1e-18;
}

double distanceToSegment(const CutSegment &s, double x, double y)
{
    const double vx = s.bx - s.ax, vy = s.by - s.ay, L2 = vx * vx + vy * vy;
    const double t = L2 > 0 ? std::clamp(((x - s.ax) * vx + (y - s.ay) * vy) / L2, 0.0, 1.0) : 0.0;
    return std::hypot(x - (s.ax + vx * t), y - (s.ay + vy * t));
}

NearCutsResult keepPointsNearCuts(const GridSpec &g, std::vector<char> &mask, const std::vector<CutSegment> &cuts,
                                  double margin, const std::vector<char> &keepOff)
{
    NearCutsResult r;
    const size_t n = static_cast<size_t>(std::max(0, g.nx)) * std::max(0, g.ny);
    if (mask.size() != n)
        mask.assign(n, 1);
    if (cuts.empty() || g.nx < 2 || g.ny < 2)
        return r;
    auto allowed = [&](size_t k) { return keepOff.size() != n || !keepOff[k]; };
    // 1) Lejos de todos los tramos: fuera
    const std::vector<char> start = mask;
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const size_t k = static_cast<size_t>(j) * g.nx + i;
            if (!mask[k])
                continue;
            const double x = g.px(i), y = g.py(j);
            bool near = false;
            for (const auto &sg : cuts) {
                const double m = sg.r + margin;
                if (x < std::min(sg.ax, sg.bx) - m || x > std::max(sg.ax, sg.bx) + m || y < std::min(sg.ay, sg.by) - m
                    || y > std::max(sg.ay, sg.by) + m)
                    continue;
                if (distanceToSegment(sg, x, y) <= m) {
                    near = true;
                    break;
                }
            }
            if (!near)
                mask[k] = 0;
        }
    // 2) Todos los extremos de los cortes dentro de lo medido (la triangulación de los activos)
    const double dx = (g.x1 - g.x0) / (g.nx - 1), dy = (g.y1 - g.y0) / (g.ny - 1);
    std::vector<geo::Point> ends;
    for (const auto &sg : cuts) {
        ends.push_back(geo::Point(sg.ax, sg.ay));
        ends.push_back(geo::Point(sg.bx, sg.by));
    }
    std::sort(ends.begin(), ends.end(), [](const geo::Point &p, const geo::Point &q) { return p.x < q.x || (p.x == q.x && p.y < q.y); });
    ends.erase(std::unique(ends.begin(), ends.end(),
                           [](const geo::Point &p, const geo::Point &q) { return std::hypot(p.x - q.x, p.y - q.y) < 1e-6; }),
               ends.end());
    auto gridOf = [&] {
        HeightGrid hg;
        hg.nx = g.nx, hg.ny = g.ny, hg.x0 = g.x0, hg.y0 = g.y0, hg.dx = dx, hg.dy = dy;
        hg.z.assign(n, 0.0);
        hg.valid.assign(n, 1);
        hg.active = mask;
        if (hg.scattered())
            hg.prepareScattered();
        return hg;
    };
    // Con menos de tres activos (o en línea) no hay triangulación: nada está cubierto
    auto meshOk = [&] { return heightSelectionProblem(g, mask).empty(); };
    auto inGrid = [&](const geo::Point &p) {
        return p.x >= g.x0 - 1e-9 && p.y >= g.y0 - 1e-9 && p.x <= g.x1 + 1e-9 && p.y <= g.y1 + 1e-9;
    };
    for (int pass = 0; pass < 64; ++pass) {
        const HeightGrid hg = gridOf();
        const bool okMesh = meshOk();
        int turned = 0;
        r.uncovered.clear();
        for (const auto &p : ends) {
            if (!inGrid(p)) {
                r.uncovered.push_back(p);   // fuera de la rejilla: no hay puntos que lo cubran
                continue;
            }
            if (okMesh && hg.inMeasured(p.x, p.y))
                continue;
            // Las esquinas de su celda (las permitidas); si ya estaban todas, el apagado más cercano
            const int i0 = std::clamp(static_cast<int>(std::floor((p.x - g.x0) / dx)), 0, g.nx - 2);
            const int j0 = std::clamp(static_cast<int>(std::floor((p.y - g.y0) / dy)), 0, g.ny - 2);
            bool any = false;
            for (int bb = 0; bb < 2; ++bb)
                for (int aa = 0; aa < 2; ++aa) {
                    const size_t k = static_cast<size_t>(j0 + bb) * g.nx + i0 + aa;
                    if (!mask[k] && allowed(k)) {
                        mask[k] = 1;
                        ++turned;
                        any = true;
                    }
                }
            if (!any) {
                double best = 1e300;
                size_t bk = n;
                for (size_t k = 0; k < n; ++k)
                    if (!mask[k] && allowed(k)) {
                        const double d = std::hypot(g.px(static_cast<int>(k % g.nx)) - p.x, g.py(static_cast<int>(k / g.nx)) - p.y);
                        if (d < best)
                            best = d, bk = k;
                    }
                if (bk < n) {
                    mask[bk] = 1;
                    ++turned;
                    any = true;
                }
            }
            if (!any)
                r.uncovered.push_back(p);
        }
        r.reactivated += turned;
        if (turned == 0)
            break;
    }
    {
        // Lo que sigue sin cubrir, con la triangulación final
        const HeightGrid hg = gridOf();
        std::vector<geo::Point> still;
        for (const auto &p : ends)
            if (!inGrid(p) || !meshOk() || !hg.inMeasured(p.x, p.y))
                still.push_back(p);
        r.uncovered = still;
    }
    for (size_t k = 0; k < n; ++k)
        r.deactivated += start[k] && !mask[k];
    return r;
}

SectionShopState extractShopState(const SectionPlan &p)
{
    SectionShopState s;
    s.done = p.done;
    s.programKey = p.programKey;
    for (const auto &sec : p.sections)
        s.sections.push_back({sec.cut, sec.fiducials, sec.fit, sec.fitSource, sec.wcoX, sec.wcoY, sec.wcoKnown});
    s.firstEdges = p.firstEdges, s.firstEdgesDate = p.firstEdgesDate;
    s.firstWcoX = p.firstWcoX, s.firstWcoY = p.firstWcoY, s.firstWcoKnown = p.firstWcoKnown;
    s.lastFit = p.lastFit, s.lastFitSource = p.lastFitSource;
    s.lastWcoX = p.lastWcoX, s.lastWcoY = p.lastWcoY, s.lastWcoKnown = p.lastWcoKnown;
    s.lastFitSection = p.lastFitSection, s.lastFiducials = p.lastFiducials, s.lastFitPrevious = p.lastFitPrevious;
    s.fiducialsDrilled = p.fiducialsDrilled, s.fiducialsDrilledNominal = p.fiducialsDrilledNominal;
    s.lastCutProgram = p.lastCutProgram, s.lastCutTool = p.lastCutTool;
    return s;
}

void applyShopState(SectionPlan &p, const SectionShopState &s)
{
    p.done = s.done;
    p.programKey = s.programKey;
    for (size_t k = 0; k < p.sections.size(); ++k) {
        auto &sec = p.sections[k];
        const SectionShopState::PerSection d = k < s.sections.size() ? s.sections[k] : SectionShopState::PerSection{};
        sec.cut = d.cut, sec.fiducials = d.fiducials, sec.fit = d.fit, sec.fitSource = d.fitSource;
        sec.wcoX = d.wcoX, sec.wcoY = d.wcoY, sec.wcoKnown = d.wcoKnown;
    }
    p.firstEdges = s.firstEdges, p.firstEdgesDate = s.firstEdgesDate;
    p.firstWcoX = s.firstWcoX, p.firstWcoY = s.firstWcoY, p.firstWcoKnown = s.firstWcoKnown;
    p.lastFit = s.lastFit, p.lastFitSource = s.lastFitSource;
    p.lastWcoX = s.lastWcoX, p.lastWcoY = s.lastWcoY, p.lastWcoKnown = s.lastWcoKnown;
    p.lastFitSection = s.lastFitSection < static_cast<int>(p.sections.size()) ? s.lastFitSection : -1;
    p.lastFiducials = s.lastFiducials, p.lastFitPrevious = s.lastFitPrevious;
    p.fiducialsDrilled = s.fiducialsDrilled, p.fiducialsDrilledNominal = s.fiducialsDrilledNominal;
    p.lastCutProgram = s.lastCutProgram, p.lastCutTool = s.lastCutTool;
}

void forgetCut(SectionPlan &p, int section)
{
    if (section < 0) {
        p.done.clear();
        p.programKey.clear();
        p.lastCutProgram = -1, p.lastCutTool = 0;
        for (auto &s : p.sections)
            s.cut = false;
        return;
    }
    if (section >= static_cast<int>(p.sections.size()))
        return;
    p.sections[static_cast<size_t>(section)].cut = false;   // (lo hecho de sus trozos lo quita quien conoce el reparto)
}

void forgetMeasurements(SectionPlan &p, int section)
{
    auto clear = [](Section &s) {
        s.fiducials.clear();
        s.fit = RigidFit{};
        s.fitSource.clear();
        s.wcoX = s.wcoY = 0;
        s.wcoKnown = false;
    };
    if (section >= 0) {
        if (section < static_cast<int>(p.sections.size()))
            clear(p.sections[static_cast<size_t>(section)]);
        if (p.lastFitSection == section) {
            p.lastFit = RigidFit{};
            p.lastFitSource.clear();
            p.lastFitSection = -1;
            p.lastFiducials.clear();
            p.lastWcoKnown = false;
        }
        return;
    }
    for (auto &s : p.sections)
        clear(s);
    p.firstEdges = EdgeResult();
    p.firstEdgesDate.clear();
    p.firstWcoKnown = false;
    p.lastFit = RigidFit{};
    p.lastFitSource.clear();
    p.lastFitSection = -1;
    p.lastFiducials.clear();
    p.lastFitPrevious = Section();
    p.lastWcoKnown = false;
    p.fiducialsDrilled = p.fiducialsDrilledNominal = false;
}

bool HeightGrid::inMeasured(double x, double y) const
{
    double qx, qy, qz;
    return measured() && nearestMeasured(x, y, qx, qy, qz);
}

bool HeightGrid::inExtrapolated(double x, double y) const
{
    const double ext = effectiveExtension();
    if (!measured() || ext <= 0)
        return false;
    double qx, qy, qz;
    if (nearestMeasured(x, y, qx, qy, qz))
        return false;
    return std::hypot(x - qx, y - qy) <= ext + 1e-9;
}

geo::Path HeightGrid::measuredOutline() const
{
    geo::Path out;
    if (!measured())
        return out;
    if (const ScatterMesh *m = mesh(); m && !m->tris.empty()) {
        std::vector<geo::Point> pts;
        for (int k : m->nodes)
            pts.push_back({x0 + (k % nx) * dx, y0 + (k / nx) * dy});
        return geo::convexHull(pts);   // la triangulación de Delaunay cubre la envolvente convexa
    }
    out.push_back({x0, y0});
    out.push_back({x1(), y0});
    out.push_back({x1(), y1()});
    out.push_back({x0, y1()});
    return out;
}

geo::Paths HeightGrid::extrapolatedZone() const
{
    const double ext = effectiveExtension();
    const geo::Path inner = measuredOutline();
    if (ext <= 0 || inner.size() < 3)
        return {};
    return geo::subtract(geo::offsetRound({inner}, ext), {inner});
}

double HeightGrid::interpolateMesh(const ScatterMesh &m, double x, double y) const
{
    auto px = [&](int k) { return x0 + (k % nx) * dx; };
    auto py = [&](int k) { return y0 + (k / nx) * dy; };
    auto zz = [&](int k) { return z[static_cast<size_t>(k)]; };
    if (m.tris.empty())
        return m.nodes.empty() ? 0.0 : zz(m.nodes.front());
    // Fuera de la rejilla se usa el borde (como en la bilineal)
    x = std::clamp(x, x0, x1());
    y = std::clamp(y, y0, y1());
    const int i = std::clamp(static_cast<int>((x - x0) / dx), 0, nx - 2), j = std::clamp(static_cast<int>((y - y0) / dy), 0, ny - 2);
    const auto &cand = m.cells[static_cast<size_t>(j) * (nx - 1) + i];
    const double tol = 1e-9 * (dx + dy);
    for (int t : cand) {
        const auto &tr = m.tris[static_cast<size_t>(t)];
        const double ax = px(tr[0]), ay = py(tr[0]), bx = px(tr[1]), by = py(tr[1]), cx = px(tr[2]), cy = py(tr[2]);
        const double d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(d) < 1e-300)
            continue;
        const double l1 = ((by - cy) * (x - cx) + (cx - bx) * (y - cy)) / d;
        const double l2 = ((cy - ay) * (x - cx) + (ax - cx) * (y - cy)) / d;
        const double l3 = 1 - l1 - l2;
        if (l1 >= -tol && l2 >= -tol && l3 >= -tol)
            return l1 * zz(tr[0]) + l2 * zz(tr[1]) + l3 * zz(tr[2]);
    }
    // Fuera de los puntos medidos: el punto más cercano del contorno de la malla
    double best = 1e300, val = 0;
    for (const auto &e : m.hull) {
        const double ax = px(e[0]), ay = py(e[0]), bx = px(e[1]), by = py(e[1]);
        const double vx = bx - ax, vy = by - ay, L2 = vx * vx + vy * vy;
        const double t = L2 > 0 ? std::clamp(((x - ax) * vx + (y - ay) * vy) / L2, 0.0, 1.0) : 0.0;
        const double qx = ax + vx * t, qy = ay + vy * t;
        const double d2 = (x - qx) * (x - qx) + (y - qy) * (y - qy);
        if (d2 < best) {
            best = d2;
            val = zz(e[0]) * (1 - t) + zz(e[1]) * t;
        }
    }
    return val;
}

double HeightGrid::interpolate(double x, double y) const
{
    if (!measured())
        return 0;
    // Fuera de lo medido, con extensión: la superficie ajustada, que parte del borde medido y se
    // le acerca con una transición suave (a la distancia de la extensión ya es solo el ajuste)
    const double ext = effectiveExtension();
    if (ext > 0) {
        double qx, qy, qz;
        if (!nearestMeasured(x, y, qx, qy, qz)) {
            const SurfaceFit &f = surfaceFit();
            if (!f.ok)
                return qz;
            const double d = std::hypot(x - qx, y - qy), dd = std::min(d, ext);
            const double ex = qx + (x - qx) * dd / d, ey = qy + (y - qy) * dd / d;
            return f.eval(ex, ey) + (qz - f.eval(qx, qy)) * (1 - smoothstep(dd / ext));
        }
        return qz;
    }
    if (const ScatterMesh *m = mesh())
        return interpolateMesh(*m, x, y);
    const double u = std::clamp((x - x0) / dx, 0.0, nx - 1.0), v = std::clamp((y - y0) / dy, 0.0, ny - 1.0);
    const int i = std::min(static_cast<int>(u), nx - 2), j = std::min(static_cast<int>(v), ny - 2);
    const double fu = u - i, fv = v - j;
    return at(i, j) * (1 - fu) * (1 - fv) + at(i + 1, j) * fu * (1 - fv) + at(i, j + 1) * (1 - fu) * fv
           + at(i + 1, j + 1) * fu * fv;
}

double HeightGrid::minZ() const
{
    return z.empty() ? 0 : *std::min_element(z.begin(), z.end());
}

double HeightGrid::maxZ() const
{
    return z.empty() ? 0 : *std::max_element(z.begin(), z.end());
}

int HeightGrid::invalidCount() const
{
    // Los desactivados no cuentan: no se intentaron medir
    int n = 0;
    for (size_t k = 0; k < valid.size(); ++k)
        n += !valid[k] && isActive(static_cast<int>(k));
    return n;
}

void HeightGrid::fillInvalid()
{
    if (!measured() || valid.size() != z.size())
        return;
    std::vector<char> known = valid;
    for (int pass = 0; pass < nx + ny; ++pass) {
        bool changed = false;
        std::vector<char> next = known;
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                const size_t k = static_cast<size_t>(j) * nx + i;
                if (known[k])
                    continue;
                double sum = 0;
                int n = 0;
                const int di[4] = {-1, 1, 0, 0}, dj[4] = {0, 0, -1, 1};
                for (int q = 0; q < 4; ++q) {
                    const int a = i + di[q], b = j + dj[q];
                    if (a < 0 || b < 0 || a >= nx || b >= ny)
                        continue;
                    const size_t kk = static_cast<size_t>(b) * nx + a;
                    if (known[kk]) {
                        sum += z[kk];
                        ++n;
                    }
                }
                if (n) {
                    z[k] = sum / n;
                    next[k] = 1;
                    changed = true;
                }
            }
        known = next;
        if (!changed)
            break;
    }
}

bool HeightGrid::usable(std::string *why, bool allowSimulated) const
{
    auto no = [&](const char *m) {
        if (why)
            *why = m;
        return false;
    };
    if (!measured())
        return no("el mapa no se ha medido");
    if (incomplete)
        return no("la medición del mapa no terminó (se canceló o falló)");
    if (simulated && !allowSimulated)
        return no("el mapa se midió en la máquina simulada");
    if (!(std::isfinite(dx) && std::isfinite(dy) && dx > 1e-6 && dy > 1e-6) || !std::isfinite(x0) || !std::isfinite(y0))
        return no("la separación de la rejilla no es válida");
    if (!valid.empty() && valid.size() != z.size())
        return no("los datos del mapa están incompletos");
    if (!active.empty() && active.size() != z.size())
        return no("los datos del mapa están incompletos");
    for (double v : z)
        if (!std::isfinite(v))
            return no("el mapa tiene alturas no válidas");
    if (!std::isfinite(refX) || !std::isfinite(refY) || !std::isfinite(extend))
        return no("el punto de referencia no es válido");
    if (maxZ() - minZ() > 3.0)
        return no("el desnivel del mapa es absurdo (más de 3 mm)");
    if (scattered()) {
        const ScatterMesh *m = mesh();
        if (!m || m->tris.empty())
            return no("los puntos medidos están alineados: no se puede interpolar");
    }
    if (!std::isfinite(correction(refX, refY)) || !std::isfinite(correction(x0, y0)) || !std::isfinite(correction(x1(), y1())))
        return no("el mapa da correcciones no válidas");
    return true;
}

bool HeightGrid::covers(double minX, double minY, double maxX, double maxY, double tol) const
{
    return measured() && minX >= x0 - tol && minY >= y0 - tol && maxX <= x1() + tol && maxY <= y1() + tol;
}

std::string heightSelectionProblem(const GridSpec &g, const std::vector<char> &active)
{
    std::vector<geo::Point> pts;
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const size_t k = static_cast<size_t>(j) * g.nx + i;
            if (active.empty() || (k < active.size() && active[k]))
                pts.push_back({g.px(i), g.py(j)});
        }
    if (pts.size() < 3)
        return "Hacen falta al menos 3 puntos activos para el mapa de alturas (hay " + std::to_string(pts.size()) + ")";
    // ¿Alguno fuera de la recta de los dos más separados?
    size_t a = 0, b = 1;
    double far = -1;
    for (size_t i = 0; i < pts.size(); ++i)
        for (size_t k = i + 1; k < pts.size(); ++k) {
            const double d = std::hypot(pts[k].x - pts[i].x, pts[k].y - pts[i].y);
            if (d > far)
                far = d, a = i, b = k;
        }
    for (const auto &q : pts) {
        const double cross = (pts[b].x - pts[a].x) * (q.y - pts[a].y) - (pts[b].y - pts[a].y) * (q.x - pts[a].x);
        if (std::fabs(cross) / std::max(1e-9, far) > 1e-3)
            return {};
    }
    return "Los puntos activos del mapa de alturas están en línea: hacen falta al menos 3 que no estén alineados";
}

std::vector<char> PointSelection::mask(int a2, int b2, int count) const
{
    std::vector<char> m(static_cast<size_t>(std::max(0, count)), 1);
    if (a2 != a || b2 != b)
        return m;
    for (int k : off)
        if (k >= 0 && k < count)
            m[static_cast<size_t>(k)] = 0;
    return m;
}

PointSelection PointSelection::fromMask(int a, int b, const std::vector<char> &mask)
{
    PointSelection s;
    s.a = a, s.b = b;
    for (size_t k = 0; k < mask.size(); ++k)
        if (!mask[k])
            s.off.push_back(static_cast<int>(k));
    return s;
}

// ---------------------------------------------------------------------------
std::vector<int> gridHoleConflicts(const GridSpec &g, const std::vector<HoleMark> &holes, double clearance)
{
    std::vector<int> out;
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i) {
            const double x = g.px(i), y = g.py(j);
            for (const auto &h : holes)
                if (std::hypot(x - h.x, y - h.y) < h.r + clearance) {
                    out.push_back(j * g.nx + i);
                    break;
                }
        }
    return out;
}

bool adjustGridAvoidingHoles(GridSpec &g, const std::vector<HoleMark> &holes, double clearance, const geo::BBox &limit,
                             double maxStretch)
{
    if (gridHoleConflicts(g, holes, clearance).empty())
        return true;
    // Variantes de cada eje por separado (más puntos, bordes movidos), de menor
    // a mayor cambio; después se combinan en ese orden.
    struct Axis {
        double a, b;
        int n;
        double cost;
    };
    auto variants = [&](double a, double b, int n, double lo, double hi) {
        std::vector<Axis> v;
        const double step = 0.25;
        const int k = static_cast<int>(std::round(maxStretch / step));
        for (int dn = 0; dn <= 6; ++dn)
            for (int da = -k; da <= k; ++da)
                for (int db = -k; db <= k; ++db) {
                    const double na = a + da * step, nb = b + db * step;
                    if (na < lo - 1e-9 || nb > hi + 1e-9 || nb - na < 1)
                        continue;
                    v.push_back({na, nb, n + dn, dn * 1.0 + (std::fabs(da) + std::fabs(db)) * step * 0.6});
                }
        std::stable_sort(v.begin(), v.end(), [](const Axis &p, const Axis &q) { return p.cost < q.cost; });
        return v;
    };
    const auto vx = variants(g.x0, g.x1, g.nx, limit.valid ? limit.minX : -1e9, limit.valid ? limit.maxX : 1e9);
    const auto vy = variants(g.y0, g.y1, g.ny, limit.valid ? limit.minY : -1e9, limit.valid ? limit.maxY : 1e9);
    long checks = 0;
    const size_t maxSum = vx.size() + vy.size();
    for (size_t sum = 0; sum < maxSum && checks < 400000; ++sum)
        for (size_t i = 0; i <= sum && i < vx.size(); ++i) {
            const size_t j = sum - i;
            if (j >= vy.size())
                continue;
            GridSpec c = g;
            c.x0 = vx[i].a, c.x1 = vx[i].b, c.nx = vx[i].n;
            c.y0 = vy[j].a, c.y1 = vy[j].b, c.ny = vy[j].n;
            ++checks;
            if (gridHoleConflicts(c, holes, clearance).empty()) {
                g = c;
                return true;
            }
        }
    return false;
}

// ---------------------------------------------------------------------------
RigidFit fitRigid(const std::vector<geo::Point> &nominal, const std::vector<geo::Point> &real)
{
    RigidFit f;
    const size_t n = std::min(nominal.size(), real.size());
    if (n < 2) {
        f.message = "Hacen falta al menos 2 puntos medidos";
        return f;
    }
    geo::Point cn{0, 0}, cr{0, 0};
    for (size_t i = 0; i < n; ++i) {
        cn.x += nominal[i].x, cn.y += nominal[i].y;
        cr.x += real[i].x, cr.y += real[i].y;
    }
    cn.x /= n, cn.y /= n, cr.x /= n, cr.y /= n;
    double sc = 0, ss = 0, spread = 0;
    for (size_t i = 0; i < n; ++i) {
        const double ax = nominal[i].x - cn.x, ay = nominal[i].y - cn.y;
        const double bx = real[i].x - cr.x, by = real[i].y - cr.y;
        sc += ax * bx + ay * by;
        ss += ax * by - ay * bx;
        spread += ax * ax + ay * ay;
    }
    if (spread < 1.0) {
        f.message = "Los puntos están demasiado juntos para calcular el giro";
        return f;
    }
    f.t.angleRad = std::atan2(ss, sc);
    const double c = std::cos(f.t.angleRad), s = std::sin(f.t.angleRad);
    f.t.tx = cr.x - (c * cn.x - s * cn.y);
    f.t.ty = cr.y - (s * cn.x + c * cn.y);
    double sum = 0;
    for (size_t i = 0; i < n; ++i) {
        const geo::Point p = f.t.apply(nominal[i]);
        const double r = std::hypot(p.x - real[i].x, p.y - real[i].y);
        f.residuals.push_back(r);
        sum += r * r;
        f.maxResidual = std::max(f.maxResidual, r);
    }
    f.rms = std::sqrt(sum / n);
    f.ok = true;
    return f;
}

Line2D fitLine(const std::vector<geo::Point> &pts)
{
    Line2D l;
    if (pts.empty())
        return l;
    double mx = 0, my = 0;
    for (const auto &p : pts)
        mx += p.x, my += p.y;
    mx /= pts.size(), my /= pts.size();
    double sxx = 0, syy = 0, sxy = 0;
    for (const auto &p : pts) {
        sxx += (p.x - mx) * (p.x - mx);
        syy += (p.y - my) * (p.y - my);
        sxy += (p.x - mx) * (p.y - my);
    }
    const double a = 0.5 * std::atan2(2 * sxy, sxx - syy);
    l.p = {mx, my};
    l.dx = std::cos(a);
    l.dy = std::sin(a);
    double e = 0;
    for (const auto &p : pts) {
        const double d = -(p.x - mx) * l.dy + (p.y - my) * l.dx;
        e += d * d;
    }
    l.rms = std::sqrt(e / pts.size());
    return l;
}

bool intersect(const Line2D &a, const Line2D &b, geo::Point &out)
{
    const double det = a.dx * (-b.dy) - a.dy * (-b.dx);
    if (std::fabs(det) < 1e-9)
        return false;
    const double rx = b.p.x - a.p.x, ry = b.p.y - a.p.y;
    const double s = (rx * (-b.dy) - ry * (-b.dx)) / det;
    out = {a.p.x + s * a.dx, a.p.y + s * a.dy};
    return true;
}

bool circleFrom3(const geo::Point &a, const geo::Point &b, const geo::Point &c, geo::Point &center, double &radius)
{
    const double d = 2 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    if (std::fabs(d) < 1e-12)
        return false;
    const double a2 = a.x * a.x + a.y * a.y, b2 = b.x * b.x + b.y * b.y, c2 = c.x * c.x + c.y * c.y;
    center.x = (a2 * (b.y - c.y) + b2 * (c.y - a.y) + c2 * (a.y - b.y)) / d;
    center.y = (a2 * (c.x - b.x) + b2 * (a.x - c.x) + c2 * (b.x - a.x)) / d;
    radius = std::hypot(a.x - center.x, a.y - center.y);
    return true;
}

// ---------------------------------------------------------------------------
std::vector<geo::Point> nominalFiducials(const board::FiducialSet &f, const board::BoardSetup &b, board::MachiningSide side)
{
    const auto T = board::machiningTransform(b, side);
    std::vector<geo::Point> out;
    for (const auto &p : f.positions)
        out.push_back(T.apply(p));
    return out;
}

geo::Point predictFiducial(const std::vector<geo::Point> &nominal, const std::vector<FiducialMeasurement> &m, size_t index)
{
    if (index >= nominal.size())
        return geo::Point(0, 0);
    std::vector<geo::Point> n, r;
    for (size_t i = 0; i < nominal.size() && i < m.size(); ++i)
        if (m[i].measured && i != index) {
            n.push_back(nominal[i]);
            r.push_back({m[i].x, m[i].y});
        }
    if (n.size() >= 2) {
        const RigidFit f = fitRigid(n, r);
        if (f.ok)
            return f.t.apply(nominal[index]);
    }
    if (n.size() == 1)
        return {nominal[index].x + r[0].x - n[0].x, nominal[index].y + r[0].y - n[0].y};
    return nominal[index];
}

// ---------------------------------------------------------------------------
int edgePointCount(const EdgeSettings &s, int edge)
{
    const auto &sp = s.spans[std::clamp(edge, 0, 3)];
    if (sp.points > 0 && sp.to > sp.from)
        return std::clamp(sp.points, 2, 12);
    return std::clamp(s.pointsPerEdge, 2, 6);
}

void edgeRange(const EdgeSettings &s, int edge, double &a, double &b)
{
    const bool horizontal = edge == 0 || edge == 2;
    const double o = horizontal ? s.cornerX : s.cornerY, L = horizontal ? s.width : s.height;
    const auto &sp = s.spans[std::clamp(edge, 0, 3)];
    if (sp.points > 0 && sp.to > sp.from) {
        a = o + sp.from, b = o + sp.to;
        return;
    }
    const double cc = std::max(0.0, s.cornerClearance);
    a = o + cc, b = o + L - cc;
}

int edgeFirstIndex(const EdgeSettings &s, int pos)
{
    const auto list = s.edgeList();
    int idx = 0;
    for (int p = 0; p < pos && p < static_cast<int>(list.size()); ++p)
        idx += edgePointCount(s, list[static_cast<size_t>(p)]);
    return idx;
}

std::vector<geo::Point> edgePlanPoints(const EdgeSettings &s)
{
    const double x0 = s.cornerX, y0 = s.cornerY, W = s.width, H = s.height;
    std::vector<geo::Point> out;
    for (int e : s.edgeList()) {
        const int n = edgePointCount(s, e);
        double a, b;
        edgeRange(s, e, a, b);
        auto at = [&](double u, double v, int k) { return u + (v - u) * k / (n - 1); };
        for (int k = 0; k < n; ++k)
            switch (e) {
            case 0: out.push_back({at(a, b, k), y0 + H}); break;
            case 1: out.push_back({x0 + W, at(a, b, k)}); break;
            case 2: out.push_back({at(b, a, k), y0}); break;   // en sentido contrario (sin volver atrás)
            default: out.push_back({x0, at(a, b, k)}); break;
            }
    }
    return out;
}

std::string edgeSelectionProblem(const EdgeSettings &s)
{
    const auto list = s.edgeList();
    const int edges = static_cast<int>(list.size());
    static const char *names[4] = {"superior", "derecho", "inferior", "izquierdo"};
    for (int pos = 0; pos < edges; ++pos) {
        const int n = edgePointCount(s, list[static_cast<size_t>(pos)]);
        const int first = edgeFirstIndex(s, pos);
        int on = 0;
        for (int k = 0; k < n; ++k) {
            const size_t i = static_cast<size_t>(first + k);
            on += s.active.empty() || (i < s.active.size() && s.active[i]);
        }
        if (on < 2)
            return std::string("El borde ") + names[list[static_cast<size_t>(pos)]] + " tiene " + std::to_string(on)
                   + " punto(s) activo(s): hacen falta al menos 2 por borde";
    }
    return {};
}

EdgeResult solveEdges(const std::vector<geo::Point> &top, const std::vector<geo::Point> &right, double width,
                      double height, std::string *error)
{
    EdgeResult r;
    r.top = top;
    r.right = right;
    if (top.size() < 2 || right.size() < 2) {
        if (error)
            *error = "Hacen falta al menos 2 puntos en cada borde";
        return r;
    }
    Line2D lt = fitLine(top), lr = fitLine(right);
    if (lt.dx < 0)
        lt.dx = -lt.dx, lt.dy = -lt.dy;
    if (lr.dy < 0)
        lr.dx = -lr.dx, lr.dy = -lr.dy;
    const double at = std::atan2(lt.dy, lt.dx);       // borde superior: dirección (cos θ, sin θ)
    const double ar = std::atan2(-lr.dx, lr.dy);      // borde derecho: dirección (−sin θ, cos θ)
    if (std::fabs(at) > 0.35 || std::fabs(ar) > 0.35) {
        if (error)
            *error = "Los bordes medidos están demasiado girados (> 20°): revise la esquina y las medidas";
        return r;
    }
    geo::Point corner;
    if (!intersect(lt, lr, corner)) {
        if (error)
            *error = "Los dos bordes son paralelos: medición incorrecta";
        return r;
    }
    const double nt = static_cast<double>(top.size()), nr = static_cast<double>(right.size());
    const double a = (at * nt + ar * nr) / (nt + nr);
    r.angleTopDeg = at * 180 / kPi;
    r.angleRightDeg = ar * 180 / kPi;
    r.angleDeg = a * 180 / kPi;
    r.squarenessDeg = r.angleTopDeg - r.angleRightDeg;
    r.rmsTop = lt.rms;
    r.rmsRight = lr.rms;
    r.corner = corner;
    const double c = std::cos(a), s = std::sin(a);
    r.center = {corner.x + c * (-width / 2) - s * (-height / 2), corner.y + s * (-width / 2) + c * (-height / 2)};
    // real = esquina_real + R·(p − (W, H))
    r.t.angleRad = a;
    r.t.tx = corner.x - (c * width - s * height);
    r.t.ty = corner.y - (s * width + c * height);
    r.measured = true;
    return r;
}

EdgeResult solveEdges(const std::vector<geo::Point> &top, const std::vector<geo::Point> &right,
                      const std::vector<geo::Point> &bottom, const std::vector<geo::Point> &left, double width,
                      double height, std::string *error)
{
    if (bottom.empty() && left.empty())
        return solveEdges(top, right, width, height, error);
    EdgeResult r;
    r.top = top, r.right = right, r.bottom = bottom, r.left = left;
    // Hace falta al menos un borde horizontal y uno vertical; cada borde medido, con 2 puntos o más
    for (const auto *e : {&top, &right, &bottom, &left})
        if (!e->empty() && e->size() < 2) {
            if (error)
                *error = "Hacen falta al menos 2 puntos en cada borde";
            return r;
        }
    if ((top.empty() && bottom.empty()) || (right.empty() && left.empty())) {
        if (error)
            *error = "Hacen falta un borde horizontal y uno vertical (al menos 2 puntos en cada uno)";
        return r;
    }
    // Ángulo de cada borde: horizontales (cos θ, sin θ); verticales (−sin θ, cos θ)
    auto horiz = [](const std::vector<geo::Point> &pts, double &rms) {
        Line2D l = fitLine(pts);
        if (l.dx < 0)
            l.dx = -l.dx, l.dy = -l.dy;
        rms = l.rms;
        return std::atan2(l.dy, l.dx);
    };
    auto vert = [](const std::vector<geo::Point> &pts, double &rms) {
        Line2D l = fitLine(pts);
        if (l.dy < 0)
            l.dx = -l.dx, l.dy = -l.dy;
        rms = l.rms;
        return std::atan2(-l.dx, l.dy);
    };
    double sumA = 0, sumN = 0, sumH = 0, nH = 0, sumV = 0, nV = 0;
    auto addEdge = [&](const std::vector<geo::Point> &pts, bool horizontal, double &rms) -> bool {
        if (pts.empty())
            return true;
        const double a = horizontal ? horiz(pts, rms) : vert(pts, rms);
        if (std::fabs(a) > 0.35)
            return false;
        const double n = static_cast<double>(pts.size());
        sumA += a * n, sumN += n;
        (horizontal ? sumH : sumV) += a * n;
        (horizontal ? nH : nV) += n;
        return true;
    };
    if (!addEdge(top, true, r.rmsTop) || !addEdge(bottom, true, r.rmsBottom) || !addEdge(right, false, r.rmsRight)
        || !addEdge(left, false, r.rmsLeft)) {
        if (error)
            *error = "Los bordes medidos están demasiado girados (> 20°): revise la esquina y las medidas";
        return r;
    }
    const double a = sumA / sumN;
    const double c = std::cos(a), s = std::sin(a);
    // Posición de cada borde en los ejes de la placa (u a lo ancho, v a lo alto)
    auto meanU = [&](const std::vector<geo::Point> &pts) {
        double m = 0;
        for (const auto &p : pts)
            m += c * p.x + s * p.y;
        return m / pts.size();
    };
    auto meanV = [&](const std::vector<geo::Point> &pts) {
        double m = 0;
        for (const auto &p : pts)
            m += -s * p.x + c * p.y;
        return m / pts.size();
    };
    double uc, vc;
    if (!right.empty() && !left.empty()) {
        const double uR = meanU(right), uL = meanU(left);
        r.measuredWidth = uR - uL;
        uc = (uR + uL) / 2;
    } else {
        uc = right.empty() ? meanU(left) + width / 2 : meanU(right) - width / 2;
    }
    if (!top.empty() && !bottom.empty()) {
        const double vT = meanV(top), vB = meanV(bottom);
        r.measuredHeight = vT - vB;
        vc = (vT + vB) / 2;
    } else {
        vc = top.empty() ? meanV(bottom) + height / 2 : meanV(top) - height / 2;
    }
    const bool badW = r.measuredWidth != 0 && (r.measuredWidth <= 0 || std::fabs(r.measuredWidth - width) > 5);
    const bool badH = r.measuredHeight != 0 && (r.measuredHeight <= 0 || std::fabs(r.measuredHeight - height) > 5);
    if (badW || badH) {
        if (error)
            *error = "Los bordes opuestos están a " + fmt(r.measuredWidth, 2) + " × " + fmt(r.measuredHeight, 2)
                     + " mm y la placa debería medir " + fmt(width, 2) + " × " + fmt(height, 2)
                     + " mm: revise las medidas o la medición";
        return r;
    }
    const double aH = sumH / nH, aV = sumV / nV;
    r.angleTopDeg = (top.empty() ? aH : horiz(top, r.rmsTop)) * 180 / kPi;
    r.angleRightDeg = (right.empty() ? aV : vert(right, r.rmsRight)) * 180 / kPi;
    r.angleDeg = a * 180 / kPi;
    // Escuadra: diferencia entre los bordes horizontales y los verticales medidos
    r.squarenessDeg = (aH - aV) * 180 / kPi;
    r.center = {c * uc - s * vc, s * uc + c * vc};
    const double uR = uc + width / 2, vT = vc + height / 2;
    r.corner = {c * uR - s * vT, s * uR + c * vT};
    // real = centro_real + R·(p − (W/2, H/2))
    r.t.angleRad = a;
    r.t.tx = r.center.x - (c * width / 2 - s * height / 2);
    r.t.ty = r.center.y - (s * width / 2 + c * height / 2);
    r.measured = true;
    return r;
}

// ---------------------------------------------------------------------------
const char *alignMethodName(AlignMethod m)
{
    switch (m) {
    case AlignMethod::None: return "Sin alineación";
    case AlignMethod::Fiducials: return "Agujeros fiduciales";
    case AlignMethod::Edges: return "Bordes de la placa";
    }
    return "?";
}

const Rigid2D *alignmentFor(const ProjectCalibration &pc, board::MachiningSide side, bool *fromOtherSide)
{
    if (fromOtherSide)
        *fromOtherSide = false;
    auto of = [&](const SideCalibration &sc) -> const Rigid2D * {
        if (pc.settings.align == AlignMethod::Fiducials && sc.fiducialFit.ok)
            return &sc.fiducialFit.t;
        if (pc.settings.align == AlignMethod::Edges && sc.edges.measured)
            return &sc.edges.t;
        return nullptr;
    };
    if (const Rigid2D *t = of(pc.side(side)))
        return t;
    if (!pc.settings.shareAlignment)
        return nullptr;
    const auto other = side == board::MachiningSide::Top ? board::MachiningSide::Bottom : board::MachiningSide::Top;
    const Rigid2D *t = of(pc.side(other));
    if (t && fromOtherSide)
        *fromOtherSide = true;
    return t;
}

std::vector<Notice> correctionNotices(const ProjectCalibration &pc, const std::vector<JobArea> &jobs)
{
    std::vector<Notice> out;
    auto add = [&](NoticeLevel l, const std::string &t, const std::string &x) { out.push_back({l, t, x}); };
    std::set<int> sides;
    for (const auto &j : jobs)
        sides.insert(j.side == board::MachiningSide::Top ? 0 : 1);
    const auto &st = pc.settings;

    // --- Mapa de alturas
    if (!st.heightMap) {
        add(NoticeLevel::Critical, "Mapa de alturas desactivado",
            "El G-code se usará sin corregir la altura del cobre. Una placa casi nunca está plana del todo "
            "(lo normal es ±0,05–0,2 mm): donde está más alta, la fresa en V corta de más y adelgaza las pistas; "
            "donde está más baja, no llega a atravesar el cobre y las pistas quedan en cortocircuito. "
            "Mídalo en Dispositivo → Calibración y actívelo en Dispositivo → Correcciones.");
    }
    for (int s : sides) {
        const auto side = s == 0 ? board::MachiningSide::Top : board::MachiningSide::Bottom;
        const SideCalibration &sc = pc.sides[s];
        const std::string cara = std::string(" (cara ") + sideName(side) + ")";
        if (st.heightMap) {
            const HeightGrid &h = sc.heightMap;
            std::string why;
            if (!h.measured()) {
                add(NoticeLevel::Warning, "Mapa de alturas sin calcular" + cara,
                    "El mapa de alturas está activado pero todavía no se ha medido para esta cara: no se aplicará "
                    "ninguna corrección de altura y el resultado puede ser inadecuado.");
            } else if (!h.usable(&why, pc.allowSimulatedMaps)) {
                add(NoticeLevel::Critical, "Mapa de alturas no válido" + cara,
                    "El mapa guardado no se aplicará porque " + why
                        + ". El G-code sale sin corregir la altura: vuelva a medir el mapa en Dispositivo → Calibración.");
            } else {
                if (h.invalidCount() > 0)
                    add(NoticeLevel::Warning, "Puntos del mapa sin contacto" + cara,
                        std::to_string(h.invalidCount()) + " punto(s) no tocaron el cobre (¿agujero o borde?): se "
                        "rellenaron con la media de sus vecinos.");
                // ¿Corta fuera de lo medido? En la zona extrapolada (aviso propio) o más allá
                const double ext = h.effectiveExtension();
                int inExtra = 0, outside = 0;
                for (const auto &j : jobs) {
                    if (!j.hasBounds || j.side != side)
                        continue;
                    std::vector<geo::Point> pts = j.cutPoints;
                    if (pts.empty())
                        pts = {{j.minX, j.minY}, {j.maxX, j.minY}, {j.maxX, j.maxY}, {j.minX, j.maxY}};
                    for (const auto &q : pts) {
                        if (h.inMeasured(q.x, q.y))
                            continue;
                        if (ext > 0 && h.inExtrapolated(q.x, q.y)) {
                            ++inExtra;
                        } else if (!h.covers(q.x, q.y, q.x, q.y)) {
                            ++outside;
                        } else if (ext <= 0 && h.scattered()) {
                            ++outside;   // dentro de la rejilla pero fuera de los puntos medidos
                        }
                    }
                }
                if (inExtra > 0)
                    add(NoticeLevel::Warning, "El trabajo corta en la zona extrapolada del mapa" + cara,
                        "Hay cortes fuera de lo medido, en la extensión del mapa (" + fmt(ext, 1)
                            + " mm, rayada en la vista): allí la altura se estima con "
                            + (h.surfaceFit().quadratic ? "una cuadrática ajustada" : "un plano ajustado")
                            + " a los puntos medidos, no se ha medido. Si puede, mida una zona más amplia.");
                if (outside > 0)
                    add(NoticeLevel::Warning, "El mapa no cubre todo el trabajo" + cara,
                        "Hay cortes fuera de la zona medida (X " + fmt(h.x0, 1) + "–" + fmt(h.x1(), 1) + ", Y "
                            + fmt(h.y0, 1) + "–" + fmt(h.y1(), 1) + " mm"
                            + (ext > 0 ? " y su extensión de " + fmt(ext, 1) + " mm" : std::string())
                            + "): allí se usa la altura del borde del mapa.");
                const double range = h.maxZ() - h.minZ();
                add(range > 0.3 ? NoticeLevel::Warning : NoticeLevel::Info, "Desnivel medido" + cara,
                    "La superficie varía " + fmt(range) + " mm en la zona medida."
                        + (range > 0.3 ? " Es mucho: revise que la placa esté bien sujeta y apoyada." : ""));
            }
        }
        // --- Alineación
        bool shared = false;
        const Rigid2D *aligned = alignmentFor(pc, side, &shared);
        if (shared) {
            const auto other = side == board::MachiningSide::Top ? "inferior" : "superior";
            add(NoticeLevel::Info, "Alineación de la otra cara" + cara,
                std::string("Se usa el giro y el desplazamiento medidos en la cara ") + other
                    + ": la placa se sujeta con ejes fijos en agujeros simétricos y, volteada, queda en la misma "
                      "posición. Si la sujeción cambió, mida también esta cara.");
        }
        switch (shared ? AlignMethod::None : st.align) {
        case AlignMethod::None: break;
        case AlignMethod::Fiducials: {
            if (pc.fiducials.positions.size() < static_cast<size_t>(board::kMinFiducials)) {
                add(NoticeLevel::Warning, "No hay fiduciales definidos",
                    "Defina 3 o 4 agujeros fiduciales en Dispositivo → Calibración y taládrelos antes de alinear.");
                break;
            }
            if (!sc.fiducialFit.ok) {
                add(NoticeLevel::Warning, "Alineación por fiduciales sin medir" + cara,
                    "La alineación está activada pero los fiduciales de esta cara no se han medido: no se aplicará y "
                    "el resultado puede ser inadecuado.");
                break;
            }
            const bool fine = pc.fiducials.kind == board::FiducialKind::Fine;
            if (fine)
                add(NoticeLevel::Warning, "Fiduciales alineados a ojo" + cara,
                    "La posición de los fiduciales finos se tomó a ojo: la precisión depende del operador (típicamente "
                    "±0,1–0,2 mm). Para pistas finas use fiduciales anchos con la sonda 3D.");
            const size_t n = sc.fiducialFit.residuals.size();
            if (n < static_cast<size_t>(board::kMinFiducials))
                add(NoticeLevel::Warning, "Pocos fiduciales medidos" + cara,
                    "Solo hay " + std::to_string(n) + " medidos: con menos de 3 no se puede comprobar el error del ajuste.");
            const double lim = fine ? 0.25 : 0.08;
            if (sc.fiducialFit.maxResidual > lim)
                add(NoticeLevel::Warning, "Error grande en los fiduciales" + cara,
                    "Un fiducial queda a " + fmt(sc.fiducialFit.maxResidual) + " mm de donde lo predice el ajuste (límite "
                        + fmt(lim, 2) + " mm). Vuelva a medirlo o revise que la placa no se haya volteado al revés.");
            break;
        }
        case AlignMethod::Edges: {
            if (!sc.edges.measured) {
                add(NoticeLevel::Warning, "Alineación por bordes sin medir" + cara,
                    "La alineación está activada pero los bordes de esta cara no se han medido: no se aplicará y el "
                    "resultado puede ser inadecuado.");
                break;
            }
            add(NoticeLevel::Warning, "Alineación por bordes" + cara,
                "Supone que la placa es rectangular y que mide exactamente " + fmt(sc.edgeSettings.width, 2) + " × "
                    + fmt(sc.edgeSettings.height, 2) + " mm: se ajusta con el borde superior y el derecho. Si el material "
                    "tiene los cantos irregulares, use fiduciales.");
            if (std::fabs(sc.edges.squarenessDeg) > 0.3)
                add(NoticeLevel::Warning, "Bordes no perpendiculares" + cara,
                    "Los bordes medidos forman " + fmt(90 + sc.edges.squarenessDeg, 2) + "°: el canto está mal cortado o la "
                    "medición falló. El giro aplicado es la media de los dos.");
            break;
        }
        }
        const Rigid2D *t = aligned;
        if (t && (std::fabs(t->angleDeg()) > 3 || std::hypot(t->tx, t->ty) > 10))
            add(NoticeLevel::Warning, "Corrección grande" + cara,
                "La placa está girada " + fmt(t->angleDeg(), 2) + "° y desplazada " + fmt(std::hypot(t->tx, t->ty), 2)
                    + " mm respecto a lo previsto. Compruebe que es correcto antes de cortar.");
    }
    if (st.align == AlignMethod::None) {
        add(NoticeLevel::Warning, "Sin alineación de la placa",
            "El G-code se ejecuta tal cual respecto al cero X Y. Es correcto en la primera operación de una placa recién "
            "colocada con el cero en su esquina; si la placa se desmontó, se volteó o ya tiene operaciones anteriores, "
            "las nuevas no coincidirán. Use fiduciales o los bordes.");
    }
    return out;
}

} // namespace adza::calib
