// SPDX-License-Identifier: MIT
#include "Calibration.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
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
double HeightGrid::interpolate(double x, double y) const
{
    if (!measured())
        return 0;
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
    return static_cast<int>(std::count(valid.begin(), valid.end(), 0));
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

bool HeightGrid::covers(double minX, double minY, double maxX, double maxY, double tol) const
{
    return measured() && minX >= x0 - tol && minY >= y0 - tol && maxX <= x1() + tol && maxY <= y1() + tol;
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
            if (!h.measured()) {
                add(NoticeLevel::Warning, "Mapa de alturas sin calcular" + cara,
                    "El mapa de alturas está activado pero todavía no se ha medido para esta cara: no se aplicará "
                    "ninguna corrección de altura y el resultado puede ser inadecuado.");
            } else {
                if (h.invalidCount() > 0)
                    add(NoticeLevel::Warning, "Puntos del mapa sin contacto" + cara,
                        std::to_string(h.invalidCount()) + " punto(s) no tocaron el cobre (¿agujero o borde?): se "
                        "rellenaron con la media de sus vecinos.");
                for (const auto &j : jobs)
                    if (j.hasBounds && (j.side == side) && !h.covers(j.minX, j.minY, j.maxX, j.maxY)) {
                        add(NoticeLevel::Warning, "El mapa no cubre todo el trabajo" + cara,
                            "Hay cortes fuera de la zona medida (X " + fmt(h.x0, 1) + "–" + fmt(h.x1(), 1) + ", Y "
                                + fmt(h.y0, 1) + "–" + fmt(h.y1(), 1) + " mm): allí se usa la altura del borde del mapa.");
                        break;
                    }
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
