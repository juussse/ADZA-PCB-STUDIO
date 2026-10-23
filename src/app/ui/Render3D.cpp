// SPDX-License-Identifier: MIT
#include "Render3D.h"

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;
constexpr double kNear = 0.05;

Vec3 vsub(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double vdot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 vcross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 vnorm(Vec3 a)
{
    const double l = std::sqrt(vdot(a, a));
    return l > 1e-12 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 1};
}
} // namespace

void Render3D::begin(int width, int height, const OrbitCamera &cam, const QRect &clip)
{
    fullW_ = std::max(1, width);
    fullH_ = std::max(1, height);
    clip_ = clip.intersected(QRect(0, 0, fullW_, fullH_));
    w_ = std::max(1, clip_.width());
    h_ = std::max(1, clip_.height());
    pos_ = cam.position();
    f_ = vnorm(vsub(cam.target, pos_));
    Vec3 up{0, 0, 1};
    if (std::fabs(vdot(f_, up)) > 0.999)
        up = {0, 1, 0};
    r_ = vnorm(vcross(f_, up));
    u_ = vcross(r_, f_);
    focal_ = (fullH_ / 2.0) / std::tan(cam.fovDeg * kDeg / 2.0);
    if (img_.width() != w_ || img_.height() != h_)
        img_ = QImage(w_, h_, QImage::Format_ARGB32_Premultiplied);
    depth_.assign(static_cast<size_t>(w_) * h_, 0.0f);
    tris_.clear();
}

bool Render3D::project(const Vec3 &p, RV &o) const
{
    const Vec3 v = vsub(p, pos_);
    const double zc = vdot(v, f_);
    if (zc < kNear)
        return false;
    o.sx = static_cast<float>(fullW_ / 2.0 + focal_ * vdot(v, r_) / zc - clip_.x());
    o.sy = static_cast<float>(fullH_ / 2.0 - focal_ * vdot(v, u_) / zc - clip_.y());
    o.iw = static_cast<float>(1.0 / zc);
    return true;
}

void Render3D::addPolygon(const std::vector<Vec3> &pts, QRgb color, float alpha, bool depthOnly)
{
    if (pts.size() < 3)
        return;
    // Sombreado plano: luz desde arriba a la izquierda y otra desde la cámara
    if (!depthOnly) {
        static const Vec3 kLight = vnorm({-0.45, -0.55, 0.75});
        const Vec3 n = vnorm(vcross(vsub(pts[1], pts[0]), vsub(pts[2], pts[0])));
        const double up = vdot(n, kLight);
        const double k = 0.35 + 0.45 * (up > 0 ? up : -0.5 * up) + 0.35 * std::fabs(vdot(n, f_));
        auto ch = [k](int v) { return std::clamp(static_cast<int>(v * k), 0, 255); };
        color = qRgb(ch(qRed(color)), ch(qGreen(color)), ch(qBlue(color)));
    }
    // Recorte en el plano cercano (coordenadas de cámara)
    struct C {
        double x, y, z;
    };
    std::vector<C> in, out;
    in.reserve(pts.size());
    for (const auto &p : pts) {
        const Vec3 v = vsub(p, pos_);
        in.push_back({vdot(v, r_), vdot(v, u_), vdot(v, f_)});
    }
    for (size_t i = 0; i < in.size(); ++i) {
        const C &a = in[i], &b = in[(i + 1) % in.size()];
        const bool ia = a.z >= kNear, ib = b.z >= kNear;
        if (ia)
            out.push_back(a);
        if (ia != ib) {
            const double t = (kNear - a.z) / (b.z - a.z);
            out.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, kNear});
        }
    }
    if (out.size() < 3)
        return;
    std::vector<RV> rv(out.size());
    for (size_t i = 0; i < out.size(); ++i) {
        rv[i].sx = static_cast<float>(fullW_ / 2.0 + focal_ * out[i].x / out[i].z - clip_.x());
        rv[i].sy = static_cast<float>(fullH_ / 2.0 - focal_ * out[i].y / out[i].z - clip_.y());
        rv[i].iw = static_cast<float>(1.0 / out[i].z);
    }
    for (size_t i = 1; i + 1 < rv.size(); ++i) {
        Tri t;
        t.v[0] = rv[0], t.v[1] = rv[i], t.v[2] = rv[i + 1];
        t.depthOnly = depthOnly;
        t.color = color;
        t.alpha = depthOnly ? 1.0f : alpha;
        t.depth = (t.v[0].iw + t.v[1].iw + t.v[2].iw) / 3;
        tris_.push_back(t);
    }
}

void Render3D::addOccluderBox(double x0, double y0, double x1, double y1, double zBottom, double zTop, bool top)
{
    const Vec3 v[8] = {{x0, y0, zBottom}, {x1, y0, zBottom}, {x1, y1, zBottom}, {x0, y1, zBottom},
                       {x0, y0, zTop},    {x1, y0, zTop},    {x1, y1, zTop},    {x0, y1, zTop}};
    const int f[6][4] = {{0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {4, 5, 6, 7}, {3, 2, 1, 0}};
    for (int i = 0; i < 6; ++i)
        if (top || i != 4)
            addPolygon({v[f[i][0]], v[f[i][1]], v[f[i][2]], v[f[i][3]]}, 0, 1, true);
}

void Render3D::setInitialDepth(const std::vector<float> &full, int fullWidth)
{
    if (fullWidth <= 0 || full.size() < static_cast<size_t>(fullWidth))
        return;
    const int fullHeight = static_cast<int>(full.size() / static_cast<size_t>(fullWidth));
    for (int y = 0; y < h_; ++y) {
        const int fy = clip_.y() + y;
        if (fy < 0 || fy >= fullHeight)
            continue;
        for (int x = 0; x < w_; ++x) {
            const int fx = clip_.x() + x;
            if (fx >= 0 && fx < fullWidth)
                depth_[static_cast<size_t>(y) * w_ + x] = full[static_cast<size_t>(fy) * fullWidth + fx];
        }
    }
}

void Render3D::addFrustum(const Vec3 &base, double h0, double h1, double r0, double r1, QRgb color, float alpha,
                          bool capBottom, bool capTop)
{
    constexpr int N = 40;
    auto pt = [&](double h, double r, int k) {
        const double a = 2 * kPi * k / N;
        return Vec3{base.x + r * std::cos(a), base.y + r * std::sin(a), base.z + h};
    };
    for (int k = 0; k < N; ++k) {
        const Vec3 a = pt(h0, r0, k), b = pt(h0, r0, k + 1), c = pt(h1, r1, k + 1), d = pt(h1, r1, k);
        if (r0 > 1e-6 && r1 > 1e-6)
            addPolygon({a, b, c, d}, color, alpha);
        else if (r0 > 1e-6)
            addPolygon({a, b, c}, color, alpha);
        else if (r1 > 1e-6)
            addPolygon({a, c, d}, color, alpha);
    }
    auto cap = [&](double h, double r, bool down) {
        if (r <= 1e-6)
            return;
        std::vector<Vec3> p;
        for (int k = 0; k < N; ++k)
            p.push_back(pt(h, r, down ? N - k : k));
        addPolygon(p, color, alpha);
    };
    if (capBottom)
        cap(h0, r0, true);
    if (capTop)
        cap(h1, r1, false);
}

void Render3D::addBox(const Vec3 &c, double hx, double hy, double z0, double z1, QRgb color, float alpha)
{
    const Vec3 v[8] = {{c.x - hx, c.y - hy, z0}, {c.x + hx, c.y - hy, z0}, {c.x + hx, c.y + hy, z0}, {c.x - hx, c.y + hy, z0},
                       {c.x - hx, c.y - hy, z1}, {c.x + hx, c.y - hy, z1}, {c.x + hx, c.y + hy, z1}, {c.x - hx, c.y + hy, z1}};
    const int f[6][4] = {{0, 1, 5, 4}, {1, 2, 6, 5}, {2, 3, 7, 6}, {3, 0, 4, 7}, {4, 5, 6, 7}, {3, 2, 1, 0}};
    for (const auto &q : f)
        addPolygon({v[q[0]], v[q[1]], v[q[2]], v[q[3]]}, color, alpha);
}

void Render3D::raster(const Tri &t)
{
    const RV &A = t.v[0], &B = t.v[1], &C = t.v[2];
    const float area = (B.sx - A.sx) * (C.sy - A.sy) - (B.sy - A.sy) * (C.sx - A.sx);
    if (std::fabs(area) < 1e-6f)
        return;
    const int ys = std::max(0, static_cast<int>(std::floor(std::min({A.sy, B.sy, C.sy}))));
    const int ye = std::min(h_ - 1, static_cast<int>(std::ceil(std::max({A.sy, B.sy, C.sy}))));
    const int xs = std::max(0, static_cast<int>(std::floor(std::min({A.sx, B.sx, C.sx}))));
    const int xe = std::min(w_ - 1, static_cast<int>(std::ceil(std::max({A.sx, B.sx, C.sx}))));
    if (xs > xe || ys > ye)
        return;
    const float inv = 1.0f / area;
    const bool translucent = !t.depthOnly && t.alpha < 0.999f;
    const float a = t.alpha;
    // Color premultiplicado
    const float cr = qRed(t.color) * a, cg = qGreen(t.color) * a, cb = qBlue(t.color) * a, ca = 255.0f * a;
    for (int y = ys; y <= ye; ++y) {
        const float py = y + 0.5f;
        auto *row = reinterpret_cast<QRgb *>(img_.scanLine(y));
        float *drow = depth_.data() + static_cast<size_t>(y) * w_;
        for (int x = xs; x <= xe; ++x) {
            const float px = x + 0.5f;
            const float w0 = ((B.sx - px) * (C.sy - py) - (B.sy - py) * (C.sx - px)) * inv;
            const float w1 = ((C.sx - px) * (A.sy - py) - (C.sy - py) * (A.sx - px)) * inv;
            const float w2 = 1.0f - w0 - w1;
            if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f)
                continue;
            const float iw = w0 * A.iw + w1 * B.iw + w2 * C.iw;
            // Un poco de margen: lo que está justo en la superficie queda tapado
            if (iw <= drow[x] * 1.0005f)
                continue;
            if (t.depthOnly) {
                drow[x] = iw;
            } else if (translucent) {
                const QRgb d = row[x];
                const float k = 1 - a;
                row[x] = qRgba(static_cast<int>(cr + qRed(d) * k), static_cast<int>(cg + qGreen(d) * k),
                               static_cast<int>(cb + qBlue(d) * k), static_cast<int>(ca + qAlpha(d) * k));
            } else {
                row[x] = t.color;
                drow[x] = iw;
            }
        }
    }
}

const QImage &Render3D::finish()
{
    img_.fill(Qt::transparent);
    // Primero lo opaco y la caja de la placa; después los translúcidos de atrás hacia delante
    for (const Tri &t : tris_)
        if (t.depthOnly || t.alpha >= 0.999f)
            raster(t);
    std::vector<const Tri *> tr;
    for (const Tri &t : tris_)
        if (!t.depthOnly && t.alpha < 0.999f)
            tr.push_back(&t);
    std::sort(tr.begin(), tr.end(), [](const Tri *x, const Tri *y) { return x->depth < y->depth; });
    for (const Tri *t : tr)
        raster(*t);
    return img_;
}

} // namespace adza::app
