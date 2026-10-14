// SPDX-License-Identifier: MIT
#include "Render3D.h"

#include <QThread>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace adza::app {

namespace {
constexpr double kDeg = 3.14159265358979323846 / 180.0;
constexpr float kNear = 0.05f;

Vec3 vsub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vcross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 vnorm(Vec3 a)
{
    const double l = std::sqrt(vdot(a, a));
    return l > 1e-12 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 1};
}

QRgb rgbScale(QRgb c, float k)
{
    auto ch = [k](int v) { return std::clamp(static_cast<int>(v * k), 0, 255); };
    return qRgb(ch(qRed(c)), ch(qGreen(c)), ch(qBlue(c)));
}

const QRgb kFr4 = qRgb(222, 210, 156);
const QRgb kCopper = qRgb(204, 125, 52);
} // namespace

// ---------------------------------------------------------------------------
void buildMinMips(const sim::HeightMap &m, std::vector<std::vector<float>> &mips, int levels)
{
    mips.assign(static_cast<size_t>(levels), {});
    int nx = m.nx(), ny = m.ny();
    mips[0].resize(static_cast<size_t>(nx) * ny);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            mips[0][static_cast<size_t>(j) * nx + i] = m.at(i, j);
    for (int L = 1; L < levels; ++L) {
        const int px = nx, py = ny;
        nx = (nx + 1) / 2;
        ny = (ny + 1) / 2;
        auto &dst = mips[static_cast<size_t>(L)];
        const auto &src = mips[static_cast<size_t>(L - 1)];
        dst.resize(static_cast<size_t>(nx) * ny);
        for (int j = 0; j < ny; ++j)
            for (int i = 0; i < nx; ++i) {
                float v = src[static_cast<size_t>(2 * j) * px + 2 * i];
                if (2 * i + 1 < px)
                    v = std::min(v, src[static_cast<size_t>(2 * j) * px + 2 * i + 1]);
                if (2 * j + 1 < py) {
                    v = std::min(v, src[static_cast<size_t>(2 * j + 1) * px + 2 * i]);
                    if (2 * i + 1 < px)
                        v = std::min(v, src[static_cast<size_t>(2 * j + 1) * px + 2 * i + 1]);
                }
                dst[static_cast<size_t>(j) * nx + i] = v;
            }
    }
}

void updateMinMips(const sim::HeightMap &m, std::vector<std::vector<float>> &mips, int i0, int j0, int i1, int j1)
{
    if (mips.empty() || mips[0].size() != static_cast<size_t>(m.nx()) * m.ny()) {
        buildMinMips(m, mips);
        return;
    }
    int nx = m.nx(), ny = m.ny();
    for (int j = std::max(0, j0); j <= std::min(ny - 1, j1); ++j)
        for (int i = std::max(0, i0); i <= std::min(nx - 1, i1); ++i)
            mips[0][static_cast<size_t>(j) * nx + i] = m.at(i, j);
    for (size_t L = 1; L < mips.size(); ++L) {
        const int px = nx, py = ny;
        nx = (nx + 1) / 2;
        ny = (ny + 1) / 2;
        i0 = std::max(0, i0 / 2), j0 = std::max(0, j0 / 2), i1 = std::min(nx - 1, i1 / 2), j1 = std::min(ny - 1, j1 / 2);
        auto &dst = mips[L];
        const auto &src = mips[L - 1];
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i) {
                float v = src[static_cast<size_t>(2 * j) * px + 2 * i];
                if (2 * i + 1 < px)
                    v = std::min(v, src[static_cast<size_t>(2 * j) * px + 2 * i + 1]);
                if (2 * j + 1 < py) {
                    v = std::min(v, src[static_cast<size_t>(2 * j + 1) * px + 2 * i]);
                    if (2 * i + 1 < px)
                        v = std::min(v, src[static_cast<size_t>(2 * j + 1) * px + 2 * i + 1]);
                }
                dst[static_cast<size_t>(j) * nx + i] = v;
            }
    }
}

// ---------------------------------------------------------------------------
void Render3D::begin(int width, int height, const OrbitCamera &cam, QRgb background)
{
    w_ = std::max(1, width);
    h_ = std::max(1, height);
    bg_ = background;
    pos_ = cam.position();
    f_ = vnorm(vsub(cam.target, pos_));
    Vec3 up{0, 0, 1};
    if (std::fabs(vdot(f_, up)) > 0.999)
        up = {0, 1, 0};
    r_ = vnorm(vcross(f_, up));
    u_ = vcross(r_, f_);
    focal_ = (h_ / 2.0) / std::tan(cam.fovDeg * kDeg / 2.0);
    if (img_.width() != w_ || img_.height() != h_)
        img_ = QImage(w_, h_, QImage::Format_RGB32);
    depth_.assign(static_cast<size_t>(w_) * h_, 0.0f);
    opaque_.clear();
    translucent_.clear();
    lines_.clear();
}

bool Render3D::project(const Vec3 &p, RV &o) const
{
    const Vec3 v = vsub(p, pos_);
    const double zc = vdot(v, f_);
    if (zc < kNear)
        return false;
    const double iw = 1.0 / zc;
    o.sx = static_cast<float>(w_ / 2.0 + focal_ * vdot(v, r_) * iw);
    o.sy = static_cast<float>(h_ / 2.0 - focal_ * vdot(v, u_) * iw);
    o.iw = static_cast<float>(iw);
    o.wx = static_cast<float>(p.x * iw);
    o.wy = static_cast<float>(p.y * iw);
    o.wz = static_cast<float>(p.z * iw);
    return true;
}

void Render3D::addTri(const RV &a, const RV &b, const RV &c, Kind k, uint8_t side, Vec3 n, QRgb color, float alpha)
{
    Tri t;
    t.v[0] = a, t.v[1] = b, t.v[2] = c;
    t.kind = k;
    t.side = side;
    t.nx = static_cast<float>(n.x), t.ny = static_cast<float>(n.y), t.nz = static_cast<float>(n.z);
    t.color = color;
    t.alpha = alpha;
    t.depth = (a.iw + b.iw + c.iw) / 3;
    (alpha < 0.999f ? translucent_ : opaque_).push_back(t);
}

void Render3D::addBoard(const BoardShade &b, const std::array<std::vector<std::vector<float>>, 2> &mips)
{
    const auto *m0 = b.map[0];
    if (!m0 || m0->nx() == 0)
        return;
    const double cell = m0->cell(), zs = b.zScale, T = b.thickness, zb = -T * zs;
    const double W = b.width, H = b.height;
    const float thr = static_cast<float>(-T + 1e-4);
    const bool drawTop = pos_.z > zb - 1e-6, drawBottom = pos_.z < 0 && b.map[1];
    constexpr int kTile = 32;
    const int nx = m0->nx(), ny = m0->ny();
    auto world = [&](int s, double x, double y, float h) -> Vec3 {
        if (s == 0)
            return {x, y, h * zs};
        const double X = b.mirrorX ? W - x : x, Y = b.mirrorX ? y : H - y;
        return {X, Y, zb - h * zs};
    };
    for (int s = 0; s < 2; ++s) {
        // La cara de arriba se recorre siempre: de ella salen los cantos exteriores
        if ((s == 1 && !drawBottom) || mips[static_cast<size_t>(s)].empty())
            continue;
        const bool surface = s == 1 || drawTop;
        const auto &mp = mips[static_cast<size_t>(s)];
        for (int tj = 0; tj * kTile < ny; ++tj) {
            for (int ti = 0; ti * kTile < nx; ++ti) {
                // Descarte por vista y nivel de detalle según la distancia
                const double x0 = ti * kTile * cell, x1 = std::min(nx, (ti + 1) * kTile) * cell;
                const double y0 = tj * kTile * cell, y1 = std::min(ny, (tj + 1) * kTile) * cell;
                int inFront = 0, left = 0, right = 0, above = 0, below = 0;
                double dmin = 1e18;
                double bx0 = x0, bx1 = x1, by0 = y0, by1 = y1;
                if (s == 1) {
                    if (b.mirrorX)
                        bx0 = W - x1, bx1 = W - x0;
                    else
                        by0 = H - y1, by1 = H - y0;
                }
                for (double x : {bx0, bx1})
                    for (double y : {by0, by1})
                        for (double z : {0.0, zb}) {
                            const Vec3 Q{x, y, z};
                            dmin = std::min(dmin, std::sqrt(vdot(vsub(Q, pos_), vsub(Q, pos_))));
                            RV r;
                            if (!project(Q, r))
                                continue;
                            ++inFront;
                            left += r.sx < 0;
                            right += r.sx >= w_;
                            above += r.sy < 0;
                            below += r.sy >= h_;
                        }
                // Distancia al punto más cercano de la caja del mosaico
                {
                    const double cx = std::clamp(pos_.x, bx0, bx1), cy = std::clamp(pos_.y, by0, by1), cz = std::clamp(pos_.z, zb, 0.0);
                    dmin = std::sqrt((cx - pos_.x) * (cx - pos_.x) + (cy - pos_.y) * (cy - pos_.y) + (cz - pos_.z) * (cz - pos_.z));
                }
                if (inFront == 0)
                    continue;
                if (inFront == 8 && (left == 8 || right == 8 || above == 8 || below == 8))
                    continue;
                const double px = cell * pixelsPerMm(std::max(dmin, 1e-3));
                int L = 0;
                while (L + 1 < static_cast<int>(mp.size()) && px * (1 << (L + 1)) <= 3.0)
                    ++L;
                const int step = 1 << L;
                const int lnx = (nx + step - 1) / step, lny = (ny + step - 1) / step;
                const auto &lv = mp[static_cast<size_t>(L)];
                const int a0 = ti * kTile / step, a1 = std::min(lnx - 1, (ti + 1) * kTile / step);
                const int b0 = tj * kTile / step, b1 = std::min(lny - 1, (tj + 1) * kTile / step);
                if (a1 <= a0 && b1 <= b0)
                    continue;
                // Vértices del mosaico
                const int vw = a1 - a0 + 1, vh = b1 - b0 + 1;
                std::vector<RV> rv(static_cast<size_t>(vw) * vh);
                std::vector<char> ok(rv.size()), thru(rv.size());
                std::vector<Vec3> wp(rv.size());
                for (int bb = 0; bb < vh; ++bb)
                    for (int aa = 0; aa < vw; ++aa) {
                        const int A = a0 + aa, B = b0 + bb;
                        const float hv = lv[static_cast<size_t>(B) * lnx + A];
                        const double x = std::min(W, (A * step + step / 2.0) * cell);
                        const double y = std::min(H, (B * step + step / 2.0) * cell);
                        const size_t k = static_cast<size_t>(bb) * vw + aa;
                        wp[k] = world(s, x, y, hv);
                        ok[k] = project(wp[k], rv[k]);
                        thru[k] = hv <= thr;
                    }
                auto tri = [&](size_t i, size_t j, size_t k) {
                    if (!ok[i] || !ok[j] || !ok[k] || (thru[i] && thru[j] && thru[k]))
                        return;
                    addTri(rv[i], rv[j], rv[k], Surface, static_cast<uint8_t>(s));
                };
                if (surface) {
                    for (int bb = 0; bb + 1 < vh; ++bb)
                        for (int aa = 0; aa + 1 < vw; ++aa) {
                            const size_t p00 = static_cast<size_t>(bb) * vw + aa, p10 = p00 + 1, p01 = p00 + vw, p11 = p01 + 1;
                            tri(p00, p10, p11);
                            tri(p00, p11, p01);
                        }
                    // Faldón en los bordes del mosaico: tapa las rendijas entre mosaicos
                    // con distinto nivel de detalle (cuelga hacia el interior de la placa)
                    const double drop = (s == 0 ? -1.0 : 1.0) * std::max(0.3, 6 * step * cell);
                    auto skirt = [&](size_t i, size_t j) {
                        if (!ok[i] || !ok[j] || thru[i] || thru[j])
                            return;
                        const Vec3 A2{wp[i].x, wp[i].y, wp[i].z + drop}, B2{wp[j].x, wp[j].y, wp[j].z + drop};
                        RV ra, rb;
                        if (!project(A2, ra) || !project(B2, rb))
                            return;
                        addTri(rv[i], rv[j], rb, Surface, static_cast<uint8_t>(s));
                        addTri(rv[i], rb, ra, Surface, static_cast<uint8_t>(s));
                    };
                    for (int aa = 0; aa + 1 < vw; ++aa) {
                        skirt(static_cast<size_t>(aa), static_cast<size_t>(aa + 1));
                        skirt(static_cast<size_t>(vh - 1) * vw + aa, static_cast<size_t>(vh - 1) * vw + aa + 1);
                    }
                    for (int bb = 0; bb + 1 < vh; ++bb) {
                        skirt(static_cast<size_t>(bb) * vw, static_cast<size_t>(bb + 1) * vw);
                        skirt(static_cast<size_t>(bb) * vw + vw - 1, static_cast<size_t>(bb + 1) * vw + vw - 1);
                    }
                }
                // Cantos exteriores de la placa (solo una vez, con la cara de arriba)
                if (s == 0) {
                    auto wall = [&](size_t i, size_t j, Vec3 n, double edgeX, double edgeY, bool alongX) {
                        Vec3 A = wp[i], B = wp[j];
                        if (alongX) {
                            A.y = edgeY;
                            B.y = edgeY;
                        } else {
                            A.x = edgeX;
                            B.x = edgeX;
                        }
                        if (vdot(n, vsub(pos_, A)) <= 0)
                            return;
                        const Vec3 A2{A.x, A.y, zb}, B2{B.x, B.y, zb};
                        RV ra, rb, rc, rd;
                        if (!project(A, ra) || !project(B, rb) || !project(B2, rc) || !project(A2, rd))
                            return;
                        addTri(ra, rb, rc, Wall, 0, n);
                        addTri(ra, rc, rd, Wall, 0, n);
                    };
                    if (b0 == 0)
                        for (int aa = 0; aa + 1 < vw; ++aa)
                            wall(static_cast<size_t>(aa), static_cast<size_t>(aa + 1), {0, -1, 0}, 0, 0, true);
                    if (b1 == lny - 1)
                        for (int aa = 0; aa + 1 < vw; ++aa)
                            wall(static_cast<size_t>(vh - 1) * vw + aa, static_cast<size_t>(vh - 1) * vw + aa + 1, {0, 1, 0}, 0, H, true);
                    if (a0 == 0)
                        for (int bb = 0; bb + 1 < vh; ++bb)
                            wall(static_cast<size_t>(bb) * vw, static_cast<size_t>(bb + 1) * vw, {-1, 0, 0}, 0, 0, false);
                    if (a1 == lnx - 1)
                        for (int bb = 0; bb + 1 < vh; ++bb)
                            wall(static_cast<size_t>(bb) * vw + vw - 1, static_cast<size_t>(bb + 1) * vw + vw - 1, {1, 0, 0}, W, 0, false);
                }
            }
        }
    }
    // Sin la cara de abajo dibujada, una tapa plana en el fondo (vista de canto)
    if (!drawBottom && pos_.z < 0) {
        RV a, c, d, e;
        if (project({0, 0, zb}, a) && project({W, 0, zb}, c) && project({W, H, zb}, d) && project({0, H, zb}, e)) {
            addTri(a, c, d, Wall, 0, {0, 0, -1});
            addTri(a, d, e, Wall, 0, {0, 0, -1});
        }
    }
}

void Render3D::addFrustum(const Vec3 &base, double h0, double h1, double r0, double r1, QRgb color, float alpha, bool caps)
{
    constexpr int N = 36;
    auto pt = [&](double h, double r, int k) {
        const double a = 2 * 3.14159265358979323846 * k / N;
        return Vec3{base.x + r * std::cos(a), base.y + r * std::sin(a), base.z + h};
    };
    auto tri3 = [&](Vec3 a, Vec3 b, Vec3 c) {
        RV ra, rb, rc;
        if (!project(a, ra) || !project(b, rb) || !project(c, rc))
            return;
        addTri(ra, rb, rc, Solid, 0, vnorm(vcross(vsub(b, a), vsub(c, a))), color, alpha);
    };
    for (int k = 0; k < N; ++k) {
        const Vec3 a = pt(h0, r0, k), b = pt(h0, r0, k + 1), c = pt(h1, r1, k + 1), d = pt(h1, r1, k);
        if (r0 > 1e-6)
            tri3(a, b, c);
        if (r1 > 1e-6)
            tri3(a, c, d);
        else
            tri3(a, b, c);
        if (caps) {
            if (r0 > 1e-6)
                tri3(Vec3{base.x, base.y, base.z + h0}, b, a);
            if (r1 > 1e-6)
                tri3(Vec3{base.x, base.y, base.z + h1}, d, c);
        }
    }
}

void Render3D::addBox(const Vec3 &c, double hx, double hy, double z0, double z1, QRgb color, float alpha)
{
    const Vec3 v[8] = {{c.x - hx, c.y - hy, z0}, {c.x + hx, c.y - hy, z0}, {c.x + hx, c.y + hy, z0}, {c.x - hx, c.y + hy, z0},
                       {c.x - hx, c.y - hy, z1}, {c.x + hx, c.y - hy, z1}, {c.x + hx, c.y + hy, z1}, {c.x - hx, c.y + hy, z1}};
    const int f[6][4] = {{0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {4, 5, 6, 7}, {3, 2, 1, 0}};
    for (const auto &q : f) {
        RV r[4];
        bool good = true;
        for (int k = 0; k < 4; ++k)
            good &= project(v[q[k]], r[k]);
        if (!good)
            continue;
        const Vec3 n = vnorm(vcross(vsub(v[q[1]], v[q[0]]), vsub(v[q[2]], v[q[0]])));
        addTri(r[0], r[1], r[2], Solid, 0, n, color, alpha);
        addTri(r[0], r[2], r[3], Solid, 0, n, color, alpha);
    }
}

void Render3D::addLine(const Vec3 &a, const Vec3 &b, QRgb color, float alpha, bool dashed)
{
    Line l;
    if (!project(a, l.a) || !project(b, l.b))
        return;
    l.color = color;
    l.alpha = alpha;
    l.dashed = dashed;
    lines_.push_back(l);
}

// ---------------------------------------------------------------------------
QRgb Render3D::shade(const Tri &t, float wx, float wy, float wz, const BoardShade &b) const
{
    // Luz: una lámpara desde arriba a la izquierda y otra desde la cámara
    static const Vec3 kLight = vnorm({-0.45, -0.55, 0.75});
    auto light = [&](Vec3 n) {
        // Luz principal por arriba y otra más débil por debajo (cara inferior), más la de la cámara
        const double up = vdot(n, kLight);
        const double d1 = up > 0 ? up : -0.6 * up, d2 = std::fabs(vdot(n, f_));
        return static_cast<float>(0.25 + 0.55 * d1 + 0.35 * d2);
    };
    const double zs = b.zScale, zb = -b.thickness * zs;
    auto band = [&](double z) {
        const double cu = b.copper * zs;
        if ((b.copperTop && z > -cu) || (b.copperBottom && z < zb + cu))
            return kCopper;
        return rgbScale(kFr4, 0.92f);
    };
    if (t.kind == Wall)
        return rgbScale(band(wz), light({t.nx, t.ny, t.nz}));
    if (t.kind == Solid)
        return rgbScale(t.color, light({t.nx, t.ny, t.nz}));
    // Superficie: color y normal a resolución completa del mapa de alturas
    const int s = t.side;
    const sim::HeightMap &m = *b.map[s];
    const double cell = m.cell();
    auto toMap = [&](double x, double y, int &i, int &j) {
        double u = x, v = y;
        if (s == 1) {
            if (b.mirrorX)
                u = b.width - x;
            else
                v = b.height - y;
        }
        i = std::clamp(static_cast<int>(u / cell), 0, m.nx() - 1);
        j = std::clamp(static_cast<int>(v / cell), 0, m.ny() - 1);
    };
    int i, j;
    toMap(wx, wy, i, j);
    const QImage &tex = *b.tex[s];
    QRgb c = tex.isNull() ? kFr4 : reinterpret_cast<const QRgb *>(tex.constScanLine(m.ny() - 1 - j))[i];
    if (qAlpha(c) == 0)
        c = band(wz);          // pared de un agujero o del contorno
    auto hz = [&](int a, int bb) {
        a = std::clamp(a, 0, m.nx() - 1);
        bb = std::clamp(bb, 0, m.ny() - 1);
        return static_cast<double>(m.at(a, bb)) * zs;
    };
    double dx = (hz(i + 1, j) - hz(i - 1, j)) / (2 * cell), dy = (hz(i, j + 1) - hz(i, j - 1)) / (2 * cell);
    Vec3 n;
    if (s == 0) {
        n = vnorm({-dx, -dy, 1});
    } else {
        // Cara de abajo (vista en espejo): la superficie mira hacia −Z
        if (b.mirrorX)
            dx = -dx;
        else
            dy = -dy;
        n = vnorm({dx, dy, -1});
    }
    return rgbScale(c, light(n));
}

void Render3D::rasterBand(int y0, int y1, const BoardShade &b, bool translucentPass)
{
    const auto &tris = translucentPass ? translucent_ : opaque_;
    for (const Tri &t : tris) {
        const RV &A = t.v[0], &B = t.v[1], &C = t.v[2];
        const float minY = std::min({A.sy, B.sy, C.sy}), maxY = std::max({A.sy, B.sy, C.sy});
        if (maxY < y0 || minY >= y1)
            continue;
        const float area = (B.sx - A.sx) * (C.sy - A.sy) - (B.sy - A.sy) * (C.sx - A.sx);
        if (std::fabs(area) < 1e-6f)
            continue;
        const int ys = std::max(y0, static_cast<int>(std::floor(minY))), ye = std::min(y1 - 1, static_cast<int>(std::ceil(maxY)));
        const int xs = std::max(0, static_cast<int>(std::floor(std::min({A.sx, B.sx, C.sx})))),
                  xe = std::min(w_ - 1, static_cast<int>(std::ceil(std::max({A.sx, B.sx, C.sx}))));
        if (xs > xe || ys > ye)
            continue;
        const float inv = 1.0f / area;
        for (int y = ys; y <= ye; ++y) {
            const float py = y + 0.5f;
            auto *row = reinterpret_cast<QRgb *>(img_.scanLine(y));
            float *drow = depth_.data() + static_cast<size_t>(y) * w_;
            for (int x = xs; x <= xe; ++x) {
                const float px = x + 0.5f;
                float w0 = ((B.sx - px) * (C.sy - py) - (B.sy - py) * (C.sx - px)) * inv;
                float w1 = ((C.sx - px) * (A.sy - py) - (C.sy - py) * (A.sx - px)) * inv;
                float w2 = 1.0f - w0 - w1;
                if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f)
                    continue;
                const float iw = w0 * A.iw + w1 * B.iw + w2 * C.iw;
                if (iw <= drow[x])
                    continue;
                const float rw = 1.0f / iw;
                const float wx = (w0 * A.wx + w1 * B.wx + w2 * C.wx) * rw;
                const float wy = (w0 * A.wy + w1 * B.wy + w2 * C.wy) * rw;
                const float wz = (w0 * A.wz + w1 * B.wz + w2 * C.wz) * rw;
                const QRgb c = shade(t, wx, wy, wz, b);
                if (translucentPass) {
                    const QRgb d = row[x];
                    const float a = t.alpha;
                    row[x] = qRgb(static_cast<int>(qRed(c) * a + qRed(d) * (1 - a)),
                                  static_cast<int>(qGreen(c) * a + qGreen(d) * (1 - a)),
                                  static_cast<int>(qBlue(c) * a + qBlue(d) * (1 - a)));
                } else {
                    row[x] = c;
                    drow[x] = iw;
                }
            }
        }
    }
}

const QImage &Render3D::finish(const BoardShade &b)
{
    img_.fill(bg_);
    const int threads = std::max(1, QThread::idealThreadCount());
    const int bands = std::min(h_, threads * 4);
    std::vector<int> ids(static_cast<size_t>(bands));
    std::iota(ids.begin(), ids.end(), 0);
    auto run = [&](bool translucent) {
        QtConcurrent::blockingMap(ids, [&](int k) {
            const int y0 = h_ * k / bands, y1 = h_ * (k + 1) / bands;
            rasterBand(y0, y1, b, translucent);
        });
    };
    run(false);
    // Líneas 3D (trayectorias) con prueba de profundidad
    for (const Line &l : lines_) {
        const float dx = l.b.sx - l.a.sx, dy = l.b.sy - l.a.sy;
        const int n = std::max(1, static_cast<int>(std::ceil(std::max(std::fabs(dx), std::fabs(dy)))));
        if (n > 20000)
            continue;
        for (int k = 0; k <= n; ++k) {
            if (l.dashed && (k / 4) % 2)
                continue;
            const float t = static_cast<float>(k) / n;
            const int x = static_cast<int>(l.a.sx + dx * t), y = static_cast<int>(l.a.sy + dy * t);
            if (x < 0 || y < 0 || x >= w_ || y >= h_)
                continue;
            const float iw = l.a.iw + (l.b.iw - l.a.iw) * t;
            const size_t idx = static_cast<size_t>(y) * w_ + x;
            if (iw * 1.003f < depth_[idx])
                continue;
            auto *row = reinterpret_cast<QRgb *>(img_.scanLine(y));
            const QRgb d = row[x];
            row[x] = qRgb(static_cast<int>(qRed(l.color) * l.alpha + qRed(d) * (1 - l.alpha)),
                          static_cast<int>(qGreen(l.color) * l.alpha + qGreen(d) * (1 - l.alpha)),
                          static_cast<int>(qBlue(l.color) * l.alpha + qBlue(d) * (1 - l.alpha)));
        }
    }
    // Translúcidos de atrás hacia delante
    std::sort(translucent_.begin(), translucent_.end(), [](const Tri &x, const Tri &y) { return x.depth < y.depth; });
    run(true);
    return img_;
}

} // namespace adza::app
