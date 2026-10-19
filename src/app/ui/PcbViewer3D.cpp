// SPDX-License-Identifier: MIT
#include "PcbViewer3D.h"
#include "Theme.h"
#include "ViewCube.h"

#include "services/ProjectModel.h"

#include <QMouseEvent>
#include <QPainter>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {

constexpr double kDeg = 3.14159265358979323846 / 180.0;

Vec3 sub(const Vec3 &a, const Vec3 &b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double dot(const Vec3 &a, const Vec3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3 &a, const Vec3 &b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalized(const Vec3 &a)
{
    const double l = std::sqrt(dot(a, a));
    return l > 0 ? Vec3{a.x / l, a.y / l, a.z / l} : a;
}

const QColor kSubstrate(181, 166, 107);   // fibra de vidrio (FR-4)
const QColor kEdge(140, 128, 80);

} // namespace

Vec3 OrbitCamera::position() const
{
    const double cp = std::cos(pitchDeg * kDeg), sp = std::sin(pitchDeg * kDeg);
    const double cy = std::cos(yawDeg * kDeg), sy = std::sin(yawDeg * kDeg);
    return {target.x + distance * cp * sy, target.y - distance * cp * cy, target.z + distance * sp};
}

bool OrbitCamera::project(const Vec3 &p, double w, double h, QPointF &out) const
{
    const Vec3 pos = position();
    const Vec3 f = normalized(sub(target, pos));
    Vec3 worldUp{0, 0, 1};
    if (std::fabs(dot(f, worldUp)) > 0.999)
        worldUp = {0, 1, 0};
    const Vec3 r = normalized(cross(f, worldUp));
    const Vec3 u = cross(r, f);
    const Vec3 v = sub(p, pos);
    const double zc = dot(v, f);
    if (zc <= 1e-6)
        return false;
    const double focal = (h / 2.0) / std::tan(fovDeg * kDeg / 2.0);
    out = QPointF(w / 2.0 + focal * dot(v, r) / zc, h / 2.0 - focal * dot(v, u) / zc);
    return true;
}

PcbViewer3D::PcbViewer3D(ProjectModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::StrongFocus);
    auto refit = [this] {
        if (!fitted_ && model_->count() > 0) {
            fitted_ = true;
            fitToBoard();
        }
        update();
    };
    connect(model_, &ProjectModel::layersReset, this, refit);
    connect(model_, &ProjectModel::layerChanged, this, [this](int) { update(); });
    connect(model_, &ProjectModel::boardChanged, this, [this] { update(); });
    connect(model_, &ProjectModel::placementChanged, this, [this] { update(); });
    connect(model_, &ProjectModel::operationChanged, this, [this](int) { update(); });
    connect(model_, &ProjectModel::operationsChanged, this, [this] { update(); });
}

QRectF PcbViewer3D::boardRect() const
{
    const auto &b = model_->board();
    if (b.stockDefined)
        return QRectF(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight);
    QRectF r = model_->designBounds();
    if (r.isNull() || r.width() <= 0)
        r = QRectF(0, 0, 100, 70);
    return r;
}

void PcbViewer3D::fitToBoard()
{
    const QRectF r = boardRect();
    cam_.target = {r.center().x(), r.center().y(), -model_->board().thickness / 2};
    const double diag = std::hypot(r.width(), r.height());
    cam_.distance = std::max(30.0, diag / (2 * std::tan(cam_.fovDeg * kDeg / 2)) * 1.25);
    update();
}

void PcbViewer3D::viewIsometric()
{
    cam_.yawDeg = -30;
    cam_.pitchDeg = 35;
    fitToBoard();
}

void PcbViewer3D::viewFromTop()
{
    cam_.yawDeg = 0;
    cam_.pitchDeg = 89;
    fitToBoard();
}

void PcbViewer3D::viewFromBottom()
{
    cam_.yawDeg = 0;
    cam_.pitchDeg = -89;
    fitToBoard();
}

bool PcbViewer3D::planeTransform(double z, const QRectF &rect, QTransform &out) const
{
    const QPolygonF src{rect.bottomLeft(), rect.bottomRight(), rect.topRight(), rect.topLeft()};
    QPolygonF dst;
    for (const QPointF &q : src) {
        QPointF s;
        if (!cam_.project({q.x(), q.y(), z}, width(), height(), s))
            return false;
        dst << s;
    }
    return QTransform::quadToQuad(src, dst, out);
}

void PcbViewer3D::drawFace(QPainter &p, const std::array<Vec3, 4> &quad, const QColor &c)
{
    QPolygonF poly;
    for (const auto &v : quad) {
        QPointF s;
        if (!cam_.project(v, width(), height(), s))
            return;
        poly << s;
    }
    p.setPen(QPen(kEdge.darker(130), 1));
    p.setBrush(c);
    p.drawPolygon(poly);
}

void PcbViewer3D::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::viewportBackground());
    p.setRenderHint(QPainter::Antialiasing, drag_ == Drag::None);

    const QRectF r = boardRect();
    const double t = model_->board().thickness;
    const Vec3 cam = cam_.position();
    const bool fromAbove = cam.z > 0;
    const bool fromBelow = cam.z < -t;

    // Caras laterales visibles (normal hacia la cámara), sombreadas por orientación
    struct Side {
        std::array<Vec3, 4> q;
        Vec3 n;
        Vec3 p0;
    };
    const double x0 = r.left(), x1 = r.right(), y0 = r.top(), y1 = r.bottom();
    const Side sides[] = {
        {{Vec3{x0, y0, 0}, Vec3{x1, y0, 0}, Vec3{x1, y0, -t}, Vec3{x0, y0, -t}}, {0, -1, 0}, {x0, y0, 0}},
        {{Vec3{x1, y0, 0}, Vec3{x1, y1, 0}, Vec3{x1, y1, -t}, Vec3{x1, y0, -t}}, {1, 0, 0}, {x1, y0, 0}},
        {{Vec3{x1, y1, 0}, Vec3{x0, y1, 0}, Vec3{x0, y1, -t}, Vec3{x1, y1, -t}}, {0, 1, 0}, {x1, y1, 0}},
        {{Vec3{x0, y1, 0}, Vec3{x0, y0, 0}, Vec3{x0, y0, -t}, Vec3{x0, y1, -t}}, {-1, 0, 0}, {x0, y1, 0}},
    };
    // Cantos como en la placa real: núcleo de FR-4 (más claro) y el cobre arriba
    // y/o abajo según sea de una o de dos caras.
    const auto &bs = model_->board();
    const bool cuTop = bs.sides == board::Sides::Double || bs.singleSidedCopper == board::CopperSide::Top;
    const bool cuBot = bs.sides == board::Sides::Double || bs.singleSidedCopper == board::CopperSide::Bottom;
    const QColor fr4(214, 203, 150), copper(205, 127, 50);
    for (const auto &s : sides) {
        if (dot(s.n, sub(cam, s.p0)) <= 0)
            continue;
        const double shade = 0.75 + 0.25 * std::fabs(s.n.x);
        drawFace(p, s.q, fr4.darker(static_cast<int>(100 / shade)));
        auto edge = [&](const Vec3 &a, const Vec3 &b) {
            QPointF sa, sb;
            if (cam_.project(a, width(), height(), sa) && cam_.project(b, width(), height(), sb)) {
                p.setPen(QPen(copper, 3, Qt::SolidLine, Qt::FlatCap));
                p.drawLine(sa, sb);
            }
        };
        if (cuTop)
            edge(s.q[0], s.q[1]);
        if (cuBot)
            edge(s.q[2], s.q[3]);
    }

    // Cara visible del material y capas de esa cara
    const double zFace = fromBelow ? -t : 0.0;
    if (fromAbove || fromBelow) {
        drawFace(p, {Vec3{x0, y0, zFace}, Vec3{x1, y0, zFace}, Vec3{x1, y1, zFace}, Vec3{x0, y1, zFace}}, QColor(214, 203, 150));

        QTransform T;
        if (planeTransform(zFace, r, T)) {
            QList<int> order = model_->drawingOrder();
            if (fromBelow)
                std::reverse(order.begin(), order.end());
            for (int i : order) {
                const LayerItem &l = model_->at(i);
                if (!l.visible)
                    continue;
                const auto side = layers::sideOf(l.function);
                // Solo las capas de la cara visible (o sin cara: taladros, contorno, auxiliares)
                if ((fromAbove && side == layers::Side::Bottom) || (fromBelow && side == layers::Side::Top)
                    || side == layers::Side::Inner)
                    continue;
                p.save();
                p.setTransform(model_->placementTransform() * T);
                p.setOpacity(model_->isFabricated(i) ? std::max(0.85, l.opacity) : 0.15);
                if (!l.source.fill.isEmpty()) {
                    if (layers::isDrill(l.function)) {
                        p.fillPath(l.source.fill, QColor(12, 12, 14)); // agujero pasante
                    } else {
                        p.fillPath(l.source.fill, l.color);
                    }
                }
                if (!l.source.hairlines.isEmpty()) {
                    QPen pen(l.color, 1.2);
                    pen.setCosmetic(true);
                    p.setPen(pen);
                    p.setBrush(Qt::NoBrush);
                    p.drawPath(l.source.hairlines);
                }
                p.restore();
            }
            // Trayectorias de las operaciones de la cara visible
            const auto visSide = fromBelow ? board::MachiningSide::Bottom : board::MachiningSide::Top;
            for (const auto &op : model_->operations()) {
                if (!op.graphics || !op.spec.enabled)
                    continue;
                const bool through = op.spec.type == cam::OperationType::Drilling
                                  || op.spec.type == cam::OperationType::Contour
                                  || op.spec.type == cam::OperationType::WorkAreaCut;
                if (op.spec.side != visSide && !through)
                    continue;
                p.save();
                p.setTransform(T);
                QPen pen(operationColor(op.spec.type), 1.0);
                pen.setCosmetic(true);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawPath(op.graphics->cuts);
                p.drawPath(op.graphics->drills);
                p.restore();
            }
        }
    }

    // Ejes en el origen de trabajo (o del diseño)
    const auto &b = model_->board();
    const Vec3 o = b.stockDefined ? Vec3{b.stockOrigin.x, b.stockOrigin.y, 0} : Vec3{0, 0, 0};
    const double L = std::max(5.0, std::min(r.width(), r.height()) * 0.15);
    struct Axis {
        Vec3 d;
        QColor c;
        const char *n;
    };
    for (const Axis &a : {Axis{{L, 0, 0}, QColor(230, 80, 80), "X"}, Axis{{0, L, 0}, QColor(80, 200, 120), "Y"},
                          Axis{{0, 0, L}, QColor(90, 150, 255), "Z"}}) {
        QPointF s0, s1;
        if (cam_.project(o, width(), height(), s0)
            && cam_.project({o.x + a.d.x, o.y + a.d.y, o.z + a.d.z}, width(), height(), s1)) {
            p.setPen(QPen(a.c, 2));
            p.drawLine(s0, s1);
            p.drawText(s1 + QPointF(4, -4), QString::fromLatin1(a.n));
        }
    }

    p.setPen(QColor(220, 220, 220, 200));
    viewcube::paint(p, cam_, viewcube::area());
    p.setPen(QColor(220, 220, 220, 200));
    p.drawText(QRectF(112, 6, width() - 120, 20), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Vista previa 3D — %1, espesor %2 mm%3. Arrastrar: girar · botón derecho: desplazar · rueda: zoom")
                   .arg(QString::fromUtf8(board::sidesName(b.sides)))
                   .arg(t, 0, 'f', 2)
                   .arg(b.stockDefined ? QString() : QStringLiteral(" (material sin definir: se usa el diseño)")));
    p.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Cámara: giro %1°, elevación %2°  ·  %3")
                   .arg(cam_.yawDeg, 0, 'f', 0)
                   .arg(cam_.pitchDeg, 0, 'f', 0)
                   .arg(fromAbove ? QStringLiteral("cara superior visible")
                        : fromBelow ? QStringLiteral("cara inferior visible")
                                    : QStringLiteral("de canto")));
}

void PcbViewer3D::mousePressEvent(QMouseEvent *e)
{
    double yaw, pitch;
    if (e->button() == Qt::LeftButton && viewcube::pick(cam_, viewcube::area(), e->position(), yaw, pitch)) {
        cam_.yawDeg = yaw;
        cam_.pitchDeg = pitch;
        drag_ = Drag::None;
        update();
        return;
    }
    last_ = e->pos();
    drag_ = e->button() == Qt::LeftButton ? Drag::Orbit : Drag::Pan;
}

void PcbViewer3D::mouseMoveEvent(QMouseEvent *e)
{
    if (drag_ == Drag::None)
        return;
    const QPoint d = e->pos() - last_;
    last_ = e->pos();
    if (drag_ == Drag::Orbit) {
        cam_.yawDeg -= d.x() * 0.4;
        cam_.pitchDeg = std::clamp(cam_.pitchDeg + d.y() * 0.4, -89.0, 89.0);
    } else {
        // Desplazar el objetivo en el plano de la vista
        const Vec3 pos = cam_.position();
        const Vec3 f = normalized(sub(cam_.target, pos));
        Vec3 up{0, 0, 1};
        if (std::fabs(dot(f, up)) > 0.999)
            up = {0, 1, 0};
        const Vec3 rr = normalized(cross(f, up));
        const Vec3 uu = cross(rr, f);
        const double k = cam_.distance * std::tan(cam_.fovDeg * kDeg / 2) * 2 / std::max(1, height());
        cam_.target.x -= (rr.x * d.x() - uu.x * d.y()) * k;
        cam_.target.y -= (rr.y * d.x() - uu.y * d.y()) * k;
        cam_.target.z -= (rr.z * d.x() - uu.z * d.y()) * k;
    }
    update();
}

void PcbViewer3D::mouseReleaseEvent(QMouseEvent *)
{
    drag_ = Drag::None;
    update();
}

void PcbViewer3D::wheelEvent(QWheelEvent *e)
{
    const double steps = e->angleDelta().y() / 120.0;
    cam_.distance = std::clamp(cam_.distance / std::pow(1.15, steps), 5.0, 5000.0);
    update();
}

} // namespace adza::app
