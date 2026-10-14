// SPDX-License-Identifier: MIT
#include "ViewCube.h"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <array>
#include <cmath>

namespace adza::app::viewcube {

namespace {
constexpr double kDeg = 3.14159265358979323846 / 180.0;

struct V {
    double x, y, z;
};
V sub(V a, V b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V cross(V a, V b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V norm(V a)
{
    const double l = std::sqrt(dot(a, a));
    return l > 0 ? V{a.x / l, a.y / l, a.z / l} : a;
}

/// Base de la cámara: derecha, arriba y dirección hacia el objetivo.
void basis(const OrbitCamera &c, V &r, V &u, V &f)
{
    const double cp = std::cos(c.pitchDeg * kDeg), sp = std::sin(c.pitchDeg * kDeg);
    const double cy = std::cos(c.yawDeg * kDeg), sy = std::sin(c.yawDeg * kDeg);
    f = norm({-cp * sy, cp * cy, -sp});     // de la cámara al objetivo
    V up{0, 0, 1};
    if (std::fabs(dot(f, up)) > 0.999)
        up = {0, 1, 0};
    r = norm(cross(f, up));
    u = cross(r, f);
}

struct Face {
    V n;
    std::array<int, 4> idx;
    const char *label;
};

const std::array<V, 8> kVerts = {V{-1, -1, -1}, V{1, -1, -1}, V{1, 1, -1}, V{-1, 1, -1},
                                 V{-1, -1, 1},  V{1, -1, 1},  V{1, 1, 1},  V{-1, 1, 1}};
const std::array<Face, 6> kFaces = {Face{{0, 0, 1}, {4, 5, 6, 7}, "SUP"},   Face{{0, 0, -1}, {3, 2, 1, 0}, "INF"},
                                    Face{{0, -1, 0}, {0, 1, 5, 4}, "FRENTE"}, Face{{0, 1, 0}, {2, 3, 7, 6}, "ATRÁS"},
                                    Face{{1, 0, 0}, {1, 2, 6, 5}, "DER"},     Face{{-1, 0, 0}, {3, 0, 4, 7}, "IZQ"}};

QPointF proj(const V &p, const V &r, const V &u, const QRectF &a)
{
    const double s = a.width() * 0.27;
    return {a.center().x() + s * dot(p, r), a.center().y() - s * dot(p, u)};
}

/// Orientación de la cámara que mira hacia -dir (dir = desde el objetivo hacia la cámara).
void orientFrom(V dir, double &yaw, double &pitch)
{
    dir = norm(dir);
    pitch = std::asin(std::clamp(dir.z, -1.0, 1.0)) / kDeg;
    pitch = std::clamp(pitch, -89.5, 89.5);
    if (std::fabs(dir.x) < 1e-9 && std::fabs(dir.y) < 1e-9)
        return;                                   // vista superior/inferior: conserva el giro
    yaw = std::atan2(dir.x, -dir.y) / kDeg;
}
} // namespace

QRectF area()
{
    return QRectF(8, 8, 96, 96);
}

void paint(QPainter &p, const OrbitCamera &cam, const QRectF &a)
{
    V r, u, f;
    basis(cam, r, u, f);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    // Caras visibles (normal hacia la cámara), de atrás adelante
    std::vector<int> order;
    for (int k = 0; k < 6; ++k)
        if (dot(kFaces[k].n, f) < -0.02)
            order.push_back(k);
    std::sort(order.begin(), order.end(), [&](int x, int y) { return dot(kFaces[x].n, f) > dot(kFaces[y].n, f); });
    QFont font = p.font();
    font.setPixelSize(10);
    font.setBold(true);
    p.setFont(font);
    for (int k : order) {
        QPolygonF poly;
        for (int i : kFaces[k].idx)
            poly << proj(kVerts[i], r, u, a);
        const double light = 0.55 + 0.45 * -dot(kFaces[k].n, f);
        const QColor c = QColor::fromRgbF(0.80 * light, 0.84 * light, 0.90 * light, 0.92);
        p.setPen(QPen(QColor(60, 66, 76), 1));
        p.setBrush(c);
        p.drawPolygon(poly);
        if (-dot(kFaces[k].n, f) > 0.35) {
            p.setPen(QColor(30, 34, 40));
            p.drawText(poly.boundingRect(), Qt::AlignCenter, QString::fromUtf8(kFaces[k].label));
        }
    }
    // Ejes
    const QPointF o = proj({-1.25, -1.25, -1.25}, r, u, a);
    auto axis = [&](V d, QColor c, const char *t) {
        const QPointF e = proj({-1.25 + d.x * 0.9, -1.25 + d.y * 0.9, -1.25 + d.z * 0.9}, r, u, a);
        p.setPen(QPen(c, 2));
        p.drawLine(o, e);
        p.drawText(e + QPointF(2, -2), QString::fromLatin1(t));
    };
    axis({1, 0, 0}, QColor(230, 70, 70), "X");
    axis({0, 1, 0}, QColor(70, 200, 90), "Y");
    axis({0, 0, 1}, QColor(80, 140, 255), "Z");
    p.restore();
}

bool pick(const OrbitCamera &cam, const QRectF &a, const QPointF &pos, double &yaw, double &pitch)
{
    if (!a.contains(pos))
        return false;
    V r, u, f;
    basis(cam, r, u, f);
    yaw = cam.yawDeg;
    pitch = cam.pitchDeg;
    // Vértices visibles: vista isométrica desde esa esquina
    double best = 9;
    int bestV = -1;
    for (int i = 0; i < 8; ++i) {
        if (dot(kVerts[i], f) > 0.3)
            continue;                               // vértice oculto
        const QPointF s = proj(kVerts[i], r, u, a);
        const double d = std::hypot(s.x() - pos.x(), s.y() - pos.y());
        if (d < best) {
            best = d;
            bestV = i;
        }
    }
    if (bestV >= 0) {
        orientFrom(kVerts[bestV], yaw, pitch);
        return true;
    }
    // Caras visibles, la más cercana primero
    std::vector<int> order;
    for (int k = 0; k < 6; ++k)
        if (dot(kFaces[k].n, f) < -0.02)
            order.push_back(k);
    std::sort(order.begin(), order.end(), [&](int x, int y) { return dot(kFaces[x].n, f) < dot(kFaces[y].n, f); });
    for (int k : order) {
        QPolygonF poly;
        for (int i : kFaces[k].idx)
            poly << proj(kVerts[i], r, u, a);
        if (poly.containsPoint(pos, Qt::OddEvenFill)) {
            const V n = kFaces[k].n;
            if (n.z != 0) {
                pitch = n.z > 0 ? 89.5 : -89.5;
            } else {
                orientFrom(n, yaw, pitch);
            }
            return true;
        }
    }
    return true;   // dentro del área pero sin cara: no hace nada, pero consume el clic
}

} // namespace adza::app::viewcube
