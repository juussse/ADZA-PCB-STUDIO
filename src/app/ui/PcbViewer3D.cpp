// SPDX-License-Identifier: MIT
#include "PcbViewer3D.h"
#include "Theme.h"
#include "PcbViewer.h"   // materialColor
#include "ViewCube.h"

#include "gcode/GcodeProgram.h"
#include "services/CamContextBuilder.h"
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
    setToolTip(QStringLiteral("Vista 3D de la placa. Arrastrar: girar · botón derecho: desplazar · rueda: acercar · "
                              "cubo: vistas fijas"));
    auto refit = [this] {
        shapeDirty_ = true;
        invalidateFaces();
        if (!fitted_ && model_->count() > 0) {
            fitted_ = true;
            fitToBoard();
        }
        update();
    };
    auto reshape = [this] {
        shapeDirty_ = true;
        invalidateFaces();
        update();
    };
    connect(model_, &ProjectModel::layersReset, this, refit);
    connect(model_, &ProjectModel::layerChanged, this, reshape);
    connect(model_, &ProjectModel::boardChanged, this, reshape);
    connect(model_, &ProjectModel::placementChanged, this, reshape);
    connect(model_, &ProjectModel::materialChanged, this, reshape);
    connect(model_, &ProjectModel::workModeChanged, this, reshape);
    connect(model_, &ProjectModel::operationChanged, this, [this](int) { update(); });
    connect(model_, &ProjectModel::operationsChanged, this, [this] { update(); });
}

void PcbViewer3D::setStandardPrograms(std::vector<std::shared_ptr<const gcode::Program>> programs)
{
    programs_ = std::move(programs);
    programPath_ = QPainterPath();
    for (const auto &pr : programs_) {
        if (!pr)
            continue;
        // Solo lo que corta (por debajo de la superficie); en programas grandes, uno de cada pocos
        const size_t step = std::max<size_t>(1, pr->moves.size() / 40000);
        for (size_t i = 0; i < pr->moves.size(); i += step) {
            const auto &mv = pr->moves[i];
            if (mv.kind == gcode::MoveKind::Rapid || std::min(mv.from.z, mv.to.z) >= 0)
                continue;
            programPath_.moveTo(mv.from.x, mv.from.y);
            programPath_.lineTo(mv.to.x, mv.to.y);
        }
    }
    update();
}

void PcbViewer3D::invalidateFaces()
{
    faceDirty_[0] = faceDirty_[1] = true;
}

double PcbViewer3D::thickness() const
{
    return model_->isStandardMode() ? std::max(0.1, model_->material().thickness) : model_->board().thickness;
}

QRectF PcbViewer3D::boardRect() const
{
    const_cast<PcbViewer3D *>(this)->ensureBoard();
    return boardBounds_;
}

void PcbViewer3D::ensureBoard()
{
    if (!shapeDirty_)
        return;
    shapeDirty_ = false;
    if (model_->isStandardMode()) {
        // Sender: el material base (madera, metal, plástico…) desde el origen de trabajo
        const auto &m = model_->material();
        boardBounds_ = QRectF(0, 0, std::max(1.0, m.width), std::max(1.0, m.height));
        boardShape_ = QPainterPath();
        boardShape_.addRect(boardBounds_);
        const double k = std::clamp(1024.0 / std::max(boardBounds_.width(), boardBounds_.height()), 1.0, 20.0);
        texMap_ = QTransform(k, 0, 0, -k, -boardBounds_.left() * k, boardBounds_.bottom() * k);
        invalidateFaces();
        return;
    }
    // La placa es su contorno (aunque la capa esté oculta: es la pieza física), colocado
    // como en el resto de las vistas; sin contorno, la caja del diseño.
    QPainterPath shape;
    shape.setFillRule(Qt::OddEvenFill);
    for (int i = 0; i < model_->count(); ++i) {
        const LayerItem &l = model_->at(i);
        if (l.function != layers::LayerFunction::BoardOutline || !l.source.gerber)
            continue;
        for (const auto &path : outlineRegionFrom(*l.source.gerber)) {
            if (path.size() < 3)
                continue;
            QPolygonF poly;
            poly.reserve(static_cast<int>(path.size()));
            for (const auto &pt : path)
                poly << QPointF(pt.x, pt.y);
            shape.addPolygon(poly);
            shape.closeSubpath();
        }
    }
    if (!shape.isEmpty())
        shape = model_->placementTransform().map(shape);
    QRectF r = shape.isEmpty() ? model_->designBounds() : shape.boundingRect();
    if (r.isNull() || r.width() <= 0 || r.height() <= 0) {
        r = QRectF(0, 0, 100, 70);
        const auto &b = model_->board();
        if (b.stockDefined)
            r = QRectF(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight);
    }
    if (shape.isEmpty())
        shape.addRect(r);
    boardShape_ = shape;
    boardBounds_ = r;
    // Textura de cada cara: hasta 2048 px por lado (unos 20-40 px por mm en placas pequeñas)
    const double k = std::clamp(2048.0 / std::max(r.width(), r.height()), 2.0, 40.0);
    texMap_ = QTransform(k, 0, 0, -k, -r.left() * k, r.bottom() * k);
    invalidateFaces();
}

QImage PcbViewer3D::renderFace(bool bottom) const
{
    const QRectF r = boardBounds_;
    const QRect px = texMap_.mapRect(r).toAlignedRect();
    QImage img(std::max(1, px.width()), std::max(1, px.height()), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setTransform(texMap_);
    if (model_->isStandardMode()) {
        // Material del Sender con su color (no como una PCB), con un leve degradado
        const QColor c = materialColor(model_->material().type);
        QLinearGradient g(r.topLeft(), r.bottomRight());
        g.setColorAt(0, c.lighter(108));
        g.setColorAt(1, c.darker(108));
        p.fillPath(boardShape_, g);
        QPen edge(c.darker(140), 1.2);
        edge.setCosmetic(true);
        p.setPen(edge);
        p.drawPath(boardShape_);
        return img;
    }

    using LF = layers::LayerFunction;
    const LF copperF = bottom ? LF::BottomCopper : LF::TopCopper;
    const LF maskF = bottom ? LF::BottomSolderMask : LF::TopSolderMask;
    const LF silkF = bottom ? LF::BottomSilkscreen : LF::TopSilkscreen;
    QPainterPath copper, mask, silk, drills;
    bool hasMask = false;
    const QTransform place = model_->placementTransform();
    for (int i = 0; i < model_->count(); ++i) {
        const LayerItem &l = model_->at(i);
        if (!l.visible || l.source.fill.isEmpty())
            continue;
        if (l.function == copperF)
            copper.addPath(place.map(l.source.fill));
        else if (l.function == maskF) {
            hasMask = true;
            mask.addPath(place.map(l.source.fill));
        } else if (l.function == silkF)
            silk.addPath(place.map(l.source.fill));
        else if (layers::isDrill(l.function))
            drills.addPath(place.map(l.source.fill));
    }
    // Colores de una placa fabricada: máscara verde, cobre bajo la máscara en verde claro,
    // cobre al descubierto dorado (acabado ENIG), serigrafía blanca y taladros pasantes.
    // Sin capa de máscara visible, el cobre se ve de color cobre sobre la placa verde.
    const QColor maskGreen(24, 96, 52), maskOverCopper(46, 132, 70), substrate(176, 160, 96);
    const QColor gold(214, 172, 86), bareCopper(214, 132, 60), silkWhite(238, 238, 232), hole(14, 14, 16);
    p.setClipPath(boardShape_);
    p.fillPath(boardShape_, maskGreen);
    if (hasMask) {
        p.fillPath(copper, maskOverCopper);
        p.save();
        p.setClipPath(mask, Qt::IntersectClip);
        p.fillPath(mask, substrate);
        p.fillPath(copper, gold);
        p.restore();
    } else {
        p.fillPath(copper, bareCopper);
    }
    if (!silk.isEmpty()) {
        p.save();
        if (hasMask) {   // la serigrafía no se imprime sobre las aberturas de la máscara
            QPainterPath noMask;
            noMask.addRect(r.adjusted(-1, -1, 1, 1));
            p.setClipPath(noMask.subtracted(mask), Qt::IntersectClip);
        }
        p.fillPath(silk, silkWhite);
        p.restore();
    }
    p.fillPath(drills, hole);
    // Canto de la placa: filete fino
    p.setClipping(false);
    QPen edge(QColor(200, 170, 80, 200), 1.2);
    edge.setCosmetic(true);
    p.setPen(edge);
    p.setBrush(Qt::NoBrush);
    p.drawPath(boardShape_);
    return img;
}

void PcbViewer3D::fitToBoard()
{
    const QRectF r = boardRect();
    cam_.target = {r.center().x(), r.center().y(), -thickness() / 2};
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
    p.setPen(QPen(c.darker(115), 1));
    p.setBrush(c);
    p.drawPolygon(poly);
}

namespace {

/// Proyección rápida para muchos puntos: la base de la cámara se calcula una vez.
struct Projector {
    Vec3 pos, r, u, f;
    double focal, cx, cy;
    Projector(const OrbitCamera &c, double w, double h)
    {
        pos = c.position();
        f = normalized(sub(c.target, pos));
        Vec3 up{0, 0, 1};
        if (std::fabs(dot(f, up)) > 0.999)
            up = {0, 1, 0};
        r = normalized(cross(f, up));
        u = cross(r, f);
        focal = (h / 2.0) / std::tan(c.fovDeg * kDeg / 2.0);
        cx = w / 2.0;
        cy = h / 2.0;
    }
    bool operator()(double x, double y, double z, QPointF &out) const
    {
        const Vec3 v{x - pos.x, y - pos.y, z - pos.z};
        const double zc = dot(v, f);
        if (zc <= 1e-3)
            return false;
        out = QPointF(cx + focal * dot(v, r) / zc, cy - focal * dot(v, u) / zc);
        return true;
    }
};

} // namespace

void PcbViewer3D::drawGround(QPainter &p, const QRectF &board, double z)
{
    // Plano punteado bajo la placa, que se desvanece al alejarse de ella (como el fondo del 2D)
    const QPointF c = board.center();
    const double reach = std::max(120.0, std::hypot(board.width(), board.height()) * 2.2);
    double step = 1;
    for (double s : {1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0})
        if (2 * reach / s <= 90) {
            step = s;
            break;
        } else {
            step = s;
        }
    const int majorEvery = step == 2 ? 5 : step == 5 || step == 50 ? 2 : 10;
    const Projector pr(cam_, width(), height());
    const bool dark = theme::viewportBackground().lightness() < 128;
    constexpr int kBuckets = 6;
    std::array<QVector<QPointF>, kBuckets> minor, major;
    const double gx0 = std::floor((c.x() - reach) / step) * step, gy0 = std::floor((c.y() - reach) / step) * step;
    const int n = static_cast<int>(std::ceil(2 * reach / step)) + 1;
    for (int j = 0; j < n; ++j) {
        const double y = gy0 + j * step;
        for (int i = 0; i < n; ++i) {
            const double x = gx0 + i * step;
            const double d = std::hypot(x - c.x(), y - c.y()) / reach;
            const double fade = std::clamp(1.1 - d, 0.0, 1.0);
            if (fade <= 0.03)
                continue;
            QPointF sp;
            if (!pr(x, y, z, sp) || !rect().contains(sp.toPoint()))
                continue;
            const int b = std::min(kBuckets - 1, static_cast<int>(fade * kBuckets));
            const bool isMajor = std::lround(x / step) % majorEvery == 0 && std::lround(y / step) % majorEvery == 0;
            (isMajor ? major : minor)[static_cast<size_t>(b)].append(sp);
        }
    }
    p.save();
    p.setRenderHint(QPainter::Antialiasing, false);
    const QColor accent = theme::accent();
    for (int b = 0; b < kBuckets; ++b) {
        const double a = (b + 0.5) / kBuckets;
        QColor cm = dark ? QColor(255, 255, 255) : QColor(0, 0, 0);
        cm.setAlphaF(a * (dark ? 0.30 : 0.25));
        p.setPen(QPen(cm, 1.6, Qt::SolidLine, Qt::SquareCap));
        p.drawPoints(minor[static_cast<size_t>(b)].constData(), static_cast<int>(minor[static_cast<size_t>(b)].size()));
        QColor ca = accent;
        ca.setAlphaF(a * 0.55);
        p.setPen(QPen(ca, 2.2, Qt::SolidLine, Qt::SquareCap));
        p.drawPoints(major[static_cast<size_t>(b)].constData(), static_cast<int>(major[static_cast<size_t>(b)].size()));
    }
    // Ejes X e Y del origen a lo largo del plano, también desvanecidos
    const auto &bd = model_->board();
    const QPointF o = bd.stockDefined && !model_->isStandardMode() ? QPointF(bd.stockOrigin.x, bd.stockOrigin.y) : QPointF(0, 0);
    p.setRenderHint(QPainter::Antialiasing, true);
    for (int axis = 0; axis < 2; ++axis) {
        const QColor base = axis == 0 ? QColor(230, 110, 70) : QColor(150, 160, 170);
        constexpr int kSeg = 24;
        for (int k = 0; k < kSeg; ++k) {
            const double t0 = -reach + 2 * reach * k / kSeg, t1 = -reach + 2 * reach * (k + 1) / kSeg;
            const double mid = (t0 + t1) / 2;
            const QPointF wm = axis == 0 ? QPointF(c.x() + mid, o.y()) : QPointF(o.x(), c.y() + mid);
            const double fade = std::clamp(1.1 - std::hypot(wm.x() - c.x(), wm.y() - c.y()) / reach, 0.0, 1.0);
            if (fade <= 0.03)
                continue;
            QPointF s0, s1;
            const bool ok = axis == 0 ? pr(c.x() + t0, o.y(), z, s0) && pr(c.x() + t1, o.y(), z, s1)
                                      : pr(o.x(), c.y() + t0, z, s0) && pr(o.x(), c.y() + t1, z, s1);
            if (!ok)
                continue;
            QColor col = base;
            col.setAlphaF(0.45 * fade);
            p.setPen(QPen(col, 1));
            p.drawLine(s0, s1);
        }
    }
    p.restore();
}

void PcbViewer3D::drawBoardSides(QPainter &p, double t)
{
    // Cantos de la placa a lo largo de su contorno: solo los que miran a la cámara, de
    // lejos a cerca, sombreados según su orientación
    const Vec3 cam = cam_.position();
    struct Quad {
        std::array<Vec3, 4> q;
        double shade, dist;
    };
    std::vector<Quad> quads;
    for (const QPolygonF &poly : boardShape_.toSubpathPolygons()) {
        const int n = static_cast<int>(poly.size());
        if (n < 3)
            continue;
        double area = 0;
        for (int i = 0; i < n; ++i)
            area += poly[i].x() * poly[(i + 1) % n].y() - poly[(i + 1) % n].x() * poly[i].y();
        const double sign = area >= 0 ? 1 : -1;   // contorno antihorario: normal = (dy, -dx)
        for (int i = 0; i < n; ++i) {
            const QPointF a = poly[i], b = poly[(i + 1) % n];
            const double dx = b.x() - a.x(), dy = b.y() - a.y();
            const double len = std::hypot(dx, dy);
            if (len < 1e-6)
                continue;
            const Vec3 nrm{sign * dy / len, -sign * dx / len, 0};
            if (dot(nrm, sub(cam, Vec3{a.x(), a.y(), 0})) <= 0)
                continue;
            const QPointF m = (a + b) / 2;
            const double dist = std::hypot(m.x() - cam.x, m.y() - cam.y);
            quads.push_back({{Vec3{a.x(), a.y(), 0}, Vec3{b.x(), b.y(), 0}, Vec3{b.x(), b.y(), -t}, Vec3{a.x(), a.y(), -t}},
                             0.7 + 0.3 * std::fabs(nrm.x), dist});
        }
    }
    std::sort(quads.begin(), quads.end(), [](const Quad &a, const Quad &b) { return a.dist > b.dist; });
    // Canto de FR-4, o del material del Sender
    const QColor edge = model_->isStandardMode() ? materialColor(model_->material().type).darker(125) : QColor(150, 138, 84);
    const Projector pr(cam_, width(), height());
    for (const Quad &q : quads) {
        QPolygonF poly;
        bool ok = true;
        for (const Vec3 &v : q.q) {
            QPointF s;
            ok = ok && pr(v.x, v.y, v.z, s);
            poly << s;
        }
        if (!ok)
            continue;
        const QColor c = edge.darker(static_cast<int>(100 / q.shade));
        p.setPen(QPen(c, 1));
        p.setBrush(c);
        p.drawPolygon(poly);
    }
}

void PcbViewer3D::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::viewportBackground());
    ensureBoard();
    const bool moving = drag_ != Drag::None;
    p.setRenderHint(QPainter::Antialiasing, !moving);

    const QRectF r = boardBounds_;
    const double t = thickness();
    const Vec3 cam = cam_.position();
    const bool fromAbove = cam.z > 0;
    const bool fromBelow = cam.z < -t;

    drawGround(p, r, -t - 0.01);
    drawBoardSides(p, t);

    // Cara visible: textura de la placa ya compuesta (máscara, cobre, serigrafía, taladros),
    // dibujada con la homografía del plano. Se recompone solo cuando cambian las capas.
    const double zFace = fromBelow ? -t : 0.0;
    QTransform T;
    if ((fromAbove || fromBelow) && planeTransform(zFace, r, T)) {
        const int side = fromBelow ? 1 : 0;
        if (faceDirty_[side] || face_[side].isNull()) {
            face_[side] = renderFace(fromBelow);
            faceDirty_[side] = false;
        }
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform, !moving);
        p.setTransform(texMap_.inverted() * T);
        p.drawImage(QPointF(texMap_.map(QPointF(r.left(), r.bottom()))), face_[side]);
        p.restore();

        // Material sin cortar alrededor (si se definió): solo su silueta
        const auto &b = model_->board();
        if (b.stockDefined && !model_->isStandardMode()) {
            const QRectF st(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight);
            QTransform Ts;
            if (planeTransform(zFace, st, Ts)) {
                p.save();
                p.setTransform(Ts);
                QPen pen(QColor(200, 180, 120, 110), 1, Qt::DashLine);
                pen.setCosmetic(true);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawRect(st);
                p.restore();
            }
        }
        // Sender: los cortes de los programas sobre el material
        if (model_->isStandardMode() && fromAbove && !programPath_.isEmpty()) {
            p.save();
            p.setTransform(T);
            QPen pen(QColor(41, 128, 185), 1.4);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(programPath_);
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

    // Ejes en el origen de trabajo (o del diseño)
    const auto &b = model_->board();
    const Vec3 o = b.stockDefined && !model_->isStandardMode() ? Vec3{b.stockOrigin.x, b.stockOrigin.y, 0} : Vec3{0, 0, 0};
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

    // Cubo de orientación arriba a la derecha; sin textos encima de la vista (la ayuda va en
    // la ayuda emergente)
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QColor(220, 220, 220, 200));
    viewcube::paint(p, cam_, viewcube::area(size()));
}

void PcbViewer3D::mousePressEvent(QMouseEvent *e)
{
    double yaw, pitch;
    if (e->button() == Qt::LeftButton && viewcube::pick(cam_, viewcube::area(size()), e->position(), yaw, pitch)) {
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
