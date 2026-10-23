// SPDX-License-Identifier: MIT
#include "ReliefRender.h"

#include <QThread>
#include <QtConcurrent/QtConcurrentMap>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace adza::app {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kNear = 0.05;

Vec3 sub3(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot3(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross3(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 norm3(Vec3 a)
{
    const double l = std::sqrt(dot3(a, a));
    return l > 1e-12 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 1};
}
} // namespace

void ReliefRenderer::render(const Params &prm, const OrbitCamera &cam, int width, int height)
{
    const int W = std::max(1, width), H = std::max(1, height);
    if (img_.width() != W || img_.height() != H)
        img_ = QImage(W, H, QImage::Format_ARGB32_Premultiplied);
    depth_.assign(static_cast<size_t>(W) * H, 0.0f);
    gx_ = gy_ = 0;
    const sim::HeightMap *m = prm.map;
    const QImage *tex = prm.colors;
    if (!m || m->nx() == 0 || !tex || tex->isNull() || tex->width() != m->nx() || tex->height() != m->ny()) {
        img_.fill(Qt::transparent);
        return;
    }
    // Rejilla: un vértice cada k celdas (y en el borde)
    const int nx = m->nx(), ny = m->ny();
    const int k = std::max(1, static_cast<int>(std::ceil(std::max(nx, ny) / double(std::max(16, prm.maxSamples)))));
    gx_ = (nx + k - 1) / k + 1;
    gy_ = (ny + k - 1) / k + 1;
    verts_.resize(static_cast<size_t>(gx_) * gy_);
    const double c = m->cell();
    const float through = static_cast<float>(-m->thickness() + 1e-4);
    // Cámara (como Render3D)
    const Vec3 pos = cam.position();
    const Vec3 f = norm3(sub3(cam.target, pos));
    Vec3 up{0, 0, 1};
    if (std::fabs(dot3(f, up)) > 0.999)
        up = {0, 1, 0};
    const Vec3 r = norm3(cross3(f, up));
    const Vec3 u = cross3(r, f);
    const double focal = (H / 2.0) / std::tan(cam.fovDeg * kPi / 180.0 / 2.0);
    const Vec3 light = norm3({-0.45, -0.55, 0.75});
    const double flatLight = 0.4 + 0.6 * light.z;
    const double zs = prm.zScale;
    auto mapZ = [zs](double z) { return z < 0 ? z * zs : z; };
    auto cellOf = [&](int vi, int vj, int &i, int &j) {
        i = std::min(nx - 1, vi * k);
        j = std::min(ny - 1, vj * k);
    };
    const float *z = m->data();
    // Vértices: proyección, coordenadas de textura y luz (por filas, en paralelo)
    std::vector<int> rows(static_cast<size_t>(gy_));
    std::iota(rows.begin(), rows.end(), 0);
    QtConcurrent::blockingMap(rows, [&](int vj) {
        for (int vi = 0; vi < gx_; ++vi) {
            int i, j;
            cellOf(vi, vj, i, j);
            V &o = verts_[static_cast<size_t>(vj) * gx_ + vi];
            const float h = z[static_cast<size_t>(j) * nx + i];
            o.iw = 0;
            o.sx = o.sy = 0;
            if (h <= through)
                continue;   // atravesado: no se dibuja
            const double x = std::min(m->width(), vi * k * c), y = std::min(m->height(), vj * k * c);
            const Vec3 v = sub3({x, y, mapZ(h)}, pos);
            const double zc = dot3(v, f);
            if (zc < kNear)
                continue;
            o.sx = static_cast<float>(W / 2.0 + focal * dot3(v, r) / zc);
            o.sy = static_cast<float>(H / 2.0 - focal * dot3(v, u) / zc);
            o.iw = static_cast<float>(1.0 / zc);
            o.u = static_cast<float>(x / c);
            o.v = static_cast<float>(ny - y / c);   // fila 0 de la textura = Y máxima
            // Normal por diferencias con los vecinos de la rejilla
            int il, jl, ir, jr, id, jd, iu, ju;
            cellOf(std::max(0, vi - 1), vj, il, jl);
            cellOf(std::min(gx_ - 1, vi + 1), vj, ir, jr);
            cellOf(vi, std::max(0, vj - 1), id, jd);
            cellOf(vi, std::min(gy_ - 1, vj + 1), iu, ju);
            const double hx = mapZ(z[static_cast<size_t>(jr) * nx + ir]) - mapZ(z[static_cast<size_t>(jl) * nx + il]);
            const double hy = mapZ(z[static_cast<size_t>(ju) * nx + iu]) - mapZ(z[static_cast<size_t>(jd) * nx + id]);
            const double dx = std::max(c, (ir - il) * c), dy = std::max(c, (ju - jd) * c);
            const Vec3 n = norm3({-hx / dx, -hy / dy, 1.0});
            const double lit = 0.4 + 0.6 * std::max(0.0, dot3(n, light));
            o.light = static_cast<float>(std::clamp(lit / flatLight, 0.35, 1.25));
        }
    });

    // Rasterizado por franjas horizontales de la pantalla, una por hilo
    const int threads = std::max(1, std::min(QThread::idealThreadCount(), 16));
    const int bandH = (H + threads - 1) / threads;
    std::vector<int> bands;
    for (int b = 0; b * bandH < H; ++b)
        bands.push_back(b);
    const int tw = tex->width(), th = tex->height();
    QtConcurrent::blockingMap(bands, [&](int band) {
        const int y0 = band * bandH, y1 = std::min(H, y0 + bandH) - 1;
        for (int y = y0; y <= y1; ++y)
            std::fill_n(reinterpret_cast<QRgb *>(img_.scanLine(y)), W, 0u);
        auto tri = [&](const V &A, const V &B, const V &C) {
            const float area = (B.sx - A.sx) * (C.sy - A.sy) - (B.sy - A.sy) * (C.sx - A.sx);
            if (std::fabs(area) < 1e-6f)
                return;
            const int ys = std::max(y0, static_cast<int>(std::floor(std::min({A.sy, B.sy, C.sy}))));
            const int ye = std::min(y1, static_cast<int>(std::ceil(std::max({A.sy, B.sy, C.sy}))));
            const int xs = std::max(0, static_cast<int>(std::floor(std::min({A.sx, B.sx, C.sx}))));
            const int xe = std::min(W - 1, static_cast<int>(std::ceil(std::max({A.sx, B.sx, C.sx}))));
            if (xs > xe || ys > ye)
                return;
            const float inv = 1.0f / area;
            // Atributos divididos por la distancia: se interpolan en pantalla y se recuperan con 1/iw
            const float au = A.u * A.iw, av = A.v * A.iw, bu = B.u * B.iw, bv = B.v * B.iw, cu = C.u * C.iw, cv = C.v * C.iw;
            for (int y = ys; y <= ye; ++y) {
                const float py = y + 0.5f;
                auto *row = reinterpret_cast<QRgb *>(img_.scanLine(y));
                float *drow = depth_.data() + static_cast<size_t>(y) * W;
                for (int x = xs; x <= xe; ++x) {
                    const float px = x + 0.5f;
                    const float w0 = ((B.sx - px) * (C.sy - py) - (B.sy - py) * (C.sx - px)) * inv;
                    const float w1 = ((C.sx - px) * (A.sy - py) - (C.sy - py) * (A.sx - px)) * inv;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < -1e-5f || w1 < -1e-5f || w2 < -1e-5f)
                        continue;
                    const float iw = w0 * A.iw + w1 * B.iw + w2 * C.iw;
                    if (iw <= drow[x])
                        continue;
                    const float tu = (w0 * au + w1 * bu + w2 * cu) / iw;
                    const float tv = (w0 * av + w1 * bv + w2 * cv) / iw;
                    const int ti = std::clamp(static_cast<int>(tu), 0, tw - 1);
                    const int tj = std::clamp(static_cast<int>(tv), 0, th - 1);
                    const QRgb col = reinterpret_cast<const QRgb *>(tex->constScanLine(tj))[ti];
                    if (qAlpha(col) == 0)
                        continue;   // celda atravesada dentro del triángulo
                    const float l = w0 * A.light + w1 * B.light + w2 * C.light;
                    row[x] = qRgb(std::min(255, static_cast<int>(qRed(col) * l)), std::min(255, static_cast<int>(qGreen(col) * l)),
                                  std::min(255, static_cast<int>(qBlue(col) * l)));
                    drow[x] = iw;
                }
            }
        };
        for (int vj = 0; vj + 1 < gy_; ++vj) {
            const V *r0 = verts_.data() + static_cast<size_t>(vj) * gx_;
            const V *r1 = r0 + gx_;
            for (int vi = 0; vi + 1 < gx_; ++vi) {
                const V &a = r0[vi], &b = r0[vi + 1], &cc = r1[vi], &d = r1[vi + 1];
                // Descarte rápido: el cuadrado no toca esta franja
                const float qmin = std::min({a.sy, b.sy, cc.sy, d.sy}), qmax = std::max({a.sy, b.sy, cc.sy, d.sy});
                if (qmax < y0 || qmin > y1 + 1)
                    continue;
                if (a.iw > 0 && b.iw > 0 && d.iw > 0)
                    tri(a, b, d);
                if (a.iw > 0 && d.iw > 0 && cc.iw > 0)
                    tri(a, d, cc);
            }
        }
    });
}

} // namespace adza::app
