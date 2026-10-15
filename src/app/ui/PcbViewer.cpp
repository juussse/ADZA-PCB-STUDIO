// SPDX-License-Identifier: MIT
#include "PcbViewer.h"
#include "Theme.h"

#include "services/ProjectModel.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentRun>

#include "services/ToolpathGraphics.h"

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {
const QColor kGridMinor(255, 255, 255, 14);
const QColor kGridMajor(255, 255, 255, 34);
const QColor kAxisX(220, 80, 80, 170);
const QColor kAxisY(80, 200, 120, 170);
const QColor kMachine(120, 170, 255);
const QColor kMeasure(255, 220, 90);

QString mm(double v, int dec = 3) { return QString::number(v, 'f', dec); }
} // namespace

PcbViewer::PcbViewer(ProjectModel *model, QWidget *parent)
    : QWidget(parent), model_(model)
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    settle_.setSingleShot(true);
    settle_.setInterval(140);
    connect(&settle_, &QTimer::timeout, this, [this] { update(); });
    connect(&render_, &QFutureWatcher<QImage>::finished, this, [this] {
        if (renderingGen_ != sceneGen_ || render_.isCanceled()) {
            update();   // llegó tarde: se pide otra al pintar
            return;
        }
        scene_ = render_.result();
        sceneView_ = pendingView_;
        sceneValid_ = sceneView_ == worldToScreen() && scene_.size() == size() * devicePixelRatioF();
        update();
    });
    connect(model_, &ProjectModel::layersReset, this, [this] {
        if (!fittedOnce_ && model_->count() > 0) {
            fittedOnce_ = true;
            fitToContent();
        }
        invalidateScene();
    });
    connect(model_, &ProjectModel::layerChanged, this, [this](int) { invalidateScene(); });
    connect(model_, &ProjectModel::boardChanged, this, [this] { invalidateScene(); });
    connect(model_, &ProjectModel::placementChanged, this, [this] { invalidateScene(); });
    connect(model_, &ProjectModel::operationsChanged, this, [this] { invalidateScene(); });
    connect(model_, &ProjectModel::operationChanged, this, [this](int) { invalidateScene(); });
}

void PcbViewer::invalidateScene()
{
    sceneValid_ = false;
    ++sceneGen_;
    update();
}

void PcbViewer::viewChanged()
{
    sceneValid_ = false;
    ++sceneGen_;
    settle_.start();   // mientras se mueve, la imagen anterior transformada
    update();
}

ViewerScene PcbViewer::buildScene() const
{
    ViewerScene s;
    s.size = size();
    s.dpr = devicePixelRatioF();
    s.view = worldToScreen();
    s.placement = model_->placementTransform();
    QList<int> order = model_->drawingOrder();
    if (side_ == ViewSide::Bottom)
        std::reverse(order.begin(), order.end());   // desde abajo, la cara inferior queda encima
    for (int i : order) {
        const LayerItem &l = model_->at(i);
        if (!l.visible)
            continue;
        ViewerScene::Layer L;
        L.fill = l.source.fill;
        L.hairlines = l.source.hairlines;
        L.color = l.color;
        // Las capas que no se fabrican con la configuración actual se atenúan
        L.opacity = (model_->isFabricated(i) ? l.opacity : l.opacity * 0.18) * layerDim_;
        L.drill = layers::isDrill(l.function);
        s.layers << L;
    }
    if (showOps_) {
        const auto &ops = model_->operations();
        QList<int> o;
        for (int i = 0; i < ops.size(); ++i)
            if (i != selectedOp_)
                o << i;
        if (selectedOp_ >= 0 && selectedOp_ < ops.size())
            o << selectedOp_;   // la seleccionada encima
        for (int i : o) {
            const auto &op = ops[i];
            if (!op.graphics || (!op.spec.enabled && i != selectedOp_) || (onlySelected_ && i != selectedOp_))
                continue;
            ViewerScene::Op O;
            O.g = op.graphics;
            O.selected = i == selectedOp_;
            O.stale = op.status == OpStatus::Stale;
            QColor col = operationColor(op.spec.type);
            col.setAlpha(O.stale ? 70 : (O.selected || selectedOp_ < 0 ? 230 : 110));
            O.color = col;
            O.index = i;
            s.ops << O;
        }
    }
    s.showToolWidth = showToolWidth_;
    return s;
}

QImage renderViewerScene(const ViewerScene &s)
{
    QImage img(s.size * s.dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(s.dpr);
    img.fill(Qt::transparent);
    if (s.size.isEmpty())
        return img;
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const auto &l : s.layers) {
        p.save();
        p.setTransform(s.placement * s.view, false);
        p.setOpacity(l.opacity);
        if (!l.fill.isEmpty()) {
            p.setPen(Qt::NoPen);
            if (l.drill) {
                // Taladros: relleno oscuro (agujero) con borde de color
                p.setBrush(QColor(12, 12, 14));
                QPen edge(l.color, 1.2);
                edge.setCosmetic(true);
                p.setPen(edge);
                p.drawPath(l.fill);
            } else {
                p.fillPath(l.fill, l.color);
            }
        }
        if (!l.hairlines.isEmpty()) {
            QPen pen(l.color, 1.2);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            p.drawPath(l.hairlines);
        }
        p.restore();
    }
    for (const auto &o : s.ops) {
        const auto &g = *o.g;
        const QColor c = o.color;
        p.save();
        p.setTransform(s.view, false);
        p.setBrush(Qt::NoBrush);
        // Ancho barrido por la herramienta (en mm reales)
        if (s.showToolWidth && g.toolWidth > 0 && !g.cuts.isEmpty()) {
            QColor w = c;
            w.setAlpha(o.selected ? 70 : 35);
            p.setPen(QPen(w, g.toolWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(g.cuts);
        }
        QPen pen(c, o.selected ? 1.8 : 1.0, o.stale ? Qt::DashLine : Qt::SolidLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.drawPath(g.cuts);
        p.drawPath(g.drills);
        // Zonas problemáticas
        p.setPen(Qt::NoPen);
        if (!g.conflicts.isEmpty())
            p.fillPath(g.conflicts, QColor(255, 40, 40, 170));
        if (!g.residual.isEmpty())
            p.fillPath(g.residual, QColor(255, 150, 0, 150));
        if (!g.outOfBounds.isEmpty())
            p.fillPath(g.outOfBounds, QColor(255, 0, 255, 170));
        p.restore();
        // Cruces en los taladros y punto de inicio (en píxeles)
        p.setPen(QPen(c, 1));
        for (const QPointF &dc : g.drillCenters) {
            const QPointF sp = s.view.map(dc);
            p.drawLine(sp + QPointF(-3, 0), sp + QPointF(3, 0));
            p.drawLine(sp + QPointF(0, -3), sp + QPointF(0, 3));
        }
        if (o.selected && g.hasFirstPoint) {
            const QPointF sp = s.view.map(g.firstPoint);
            p.setBrush(c);
            p.drawEllipse(sp, 4, 4);
            p.setBrush(Qt::NoBrush);
            p.drawText(sp + QPointF(7, -7), QStringLiteral("inicio (paso %1)").arg(o.index + 1));
        }
    }
    return img;
}

void PcbViewer::startRender(bool sync)
{
    ViewerScene s = buildScene();
    pendingView_ = s.view;
    renderingGen_ = sceneGen_;
    if (sync) {
        scene_ = renderViewerScene(s);
        sceneView_ = s.view;
        sceneValid_ = true;
        return;
    }
    if (render_.isRunning())
        return;   // al terminar se compara la generación y, si hace falta, se pide otra
    render_.setFuture(QtConcurrent::run([s] { return renderViewerScene(s); }));
}

void PcbViewer::setShowOperations(bool on)
{
    showOps_ = on;
    invalidateScene();
}

void PcbViewer::setSelectedOperation(int index)
{
    selectedOp_ = index;
    invalidateScene();
}

void PcbViewer::setOnlySelectedOperation(bool on)
{
    onlySelected_ = on;
    invalidateScene();
}

void PcbViewer::setLayerDimming(double factor)
{
    layerDim_ = std::clamp(factor, 0.05, 1.0);
    invalidateScene();
}

void PcbViewer::setShowToolWidth(bool on)
{
    showToolWidth_ = on;
    invalidateScene();
}

void PcbViewer::setViewSide(ViewSide s)
{
    if (s == side_)
        return;
    // Conservar el punto del mundo que está en el centro de la pantalla
    const QPointF c = toWorld(QPointF(width() / 2.0, height() / 2.0));
    side_ = s;
    origin_.setX(width() / 2.0 - mirror() * c.x() * scale_);
    emit viewSideChanged(s);
    invalidateScene();   // cambia el orden de las capas
}

void PcbViewer::setMachine(const machine::MachineProfile &m)
{
    machine_ = m;
    hasMachine_ = true;
    update();
}

void PcbViewer::setShowGrid(bool on)
{
    showGrid_ = on;
    update();
}

void PcbViewer::setShowMachineArea(bool on)
{
    showMachineArea_ = on;
    update();
}

void PcbViewer::setTool(Tool t)
{
    tool_ = t;
    setCursor(t == Tool::Measure ? Qt::CrossCursor : Qt::ArrowCursor);
    if (t != Tool::Measure) {
        measure_ = MeasureState::Idle;
        emit measurementChanged({});
    }
    update();
}

QTransform PcbViewer::worldToScreen() const
{
    // x' = s·x + ox ;  y' = −s·y + oy   (Y hacia arriba en el mundo)
    // En la vista inferior además x' = −s·x + ox (espejo horizontal).
    return QTransform(mirror() * scale_, 0, 0, -scale_, origin_.x(), origin_.y());
}

QPointF PcbViewer::toWorld(const QPointF &s) const
{
    return QPointF((s.x() - origin_.x()) / (mirror() * scale_), (origin_.y() - s.y()) / scale_);
}

void PcbViewer::fitToContent()
{
    QRectF r = model_->visibleBounds();
    if (r.isNull() || r.width() <= 0 || r.height() <= 0) {
        r = model_->allBounds();
    }
    if ((r.isNull() || r.width() <= 0) && hasMachine_)
        r = QRectF(0, 0, machine_.travelX, machine_.travelY);
    if (r.isNull() || r.width() <= 0 || r.height() <= 0)
        r = QRectF(0, 0, 100, 100);
    const double margin = 0.08;
    const double sx = width() / (r.width() * (1 + 2 * margin));
    const double sy = height() / (r.height() * (1 + 2 * margin));
    scale_ = std::clamp(std::min(sx, sy), 0.05, 20000.0);
    const QPointF c = r.center();
    origin_ = QPointF(width() / 2.0 - mirror() * c.x() * scale_, height() / 2.0 + c.y() * scale_);
    viewChanged();
}

void PcbViewer::zoomBy(double factor)
{
    zoomAt(QPointF(width() / 2.0, height() / 2.0), factor);
}

void PcbViewer::zoomAt(const QPointF &screen, double factor)
{
    const QPointF w = toWorld(screen);
    scale_ = std::clamp(scale_ * factor, 0.05, 20000.0);
    // Mantener el punto bajo el cursor fijo
    origin_ = QPointF(screen.x() - mirror() * w.x() * scale_, screen.y() + w.y() * scale_);
    viewChanged();
}

// ---------------------------------------------------------------------------
void PcbViewer::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), theme::viewportBackground());
    // Rejilla y área de máquina: líneas rectas, sin suavizado (mucho más rápido)
    p.setRenderHint(QPainter::Antialiasing, false);
    if (showGrid_)
        drawGrid(p);
    if (showMachineArea_ && hasMachine_)
        drawMachineArea(p);
    p.setRenderHint(QPainter::Antialiasing, true);
    drawStock(p);
    // Capas y trayectorias: imagen guardada. Durante un gesto (o mientras se pinta la
    // nueva en otro hilo) se usa la anterior transformada a la vista actual.
    const QTransform view = worldToScreen();
    const bool sizeOk = scene_.size() == size() * devicePixelRatioF();
    if (!sceneValid_ && !settle_.isActive()) {
        if (scene_.isNull() || !sizeOk) {
            if (scene_.isNull())
                startRender(true);   // la primera vez, al momento
            else
                startRender(false);
        } else {
            startRender(false);
        }
    }
    if (!scene_.isNull()) {
        p.save();
        if (!(sceneValid_ && sceneView_ == view)) {
            bool inv = false;
            const QTransform back = sceneView_.inverted(&inv);
            if (inv)
                p.setTransform(back * view, false);
        }
        p.setRenderHint(QPainter::SmoothPixmapTransform, !(sceneValid_ && sceneView_ == view));
        p.drawImage(QPointF(0, 0), scene_);
        p.restore();
    }
    drawMeasurement(p);
    drawOverlay(p);
}

void PcbViewer::drawGrid(QPainter &p)
{
    // Paso menor: 1-2-5 × 10^k mm con al menos 12 px de separación
    double step = 0.001;
    const double bases[] = {1, 2, 5};
    for (int k = -3; k <= 4; ++k) {
        bool found = false;
        for (double b : bases) {
            const double s = b * std::pow(10.0, k);
            if (s * scale_ >= 12) {
                step = s;
                found = true;
                break;
            }
        }
        if (found)
            break;
    }
    // Líneas mayores en la siguiente potencia de 10 (1→10, 2→10, 5→10)
    const double mant = std::round(step / std::pow(10.0, std::floor(std::log10(step) + 1e-9)));
    const double major = step * (mant == 1 ? 10 : mant == 2 ? 5 : 2);

    const QPointF tl = toWorld(QPointF(0, 0));
    const QPointF br = toWorld(QPointF(width(), height()));
    const double xlo = std::min(tl.x(), br.x()), xhi = std::max(tl.x(), br.x());
    const double x0 = std::floor(xlo / step) * step, x1 = xhi;
    const double y0 = std::floor(br.y() / step) * step, y1 = tl.y();
    const auto t = worldToScreen();

    QPen minor(kGridMinor, 1);
    QPen maj(kGridMajor, 1);
    for (double x = x0; x <= x1; x += step) {
        const bool isMajor = std::fabs(std::remainder(x, major)) < step * 0.01;
        p.setPen(isMajor ? maj : minor);
        const double sx = std::round(t.map(QPointF(x, 0)).x());
        p.drawLine(QPointF(sx, 0), QPointF(sx, height()));
    }
    for (double y = y0; y <= y1; y += step) {
        const bool isMajor = std::fabs(std::remainder(y, major)) < step * 0.01;
        p.setPen(isMajor ? maj : minor);
        const double sy = std::round(t.map(QPointF(0, y)).y());
        p.drawLine(QPointF(0, sy), QPointF(width(), sy));
    }
    // Ejes del origen de coordenadas de los archivos
    const QPointF o = t.map(QPointF(0, 0));
    p.setPen(QPen(kAxisX, 1.5));
    p.drawLine(QPointF(o.x(), o.y()), QPointF(o.x() + 40 * mirror(), o.y()));
    p.setPen(QPen(kAxisY, 1.5));
    p.drawLine(QPointF(o.x(), o.y()), QPointF(o.x(), o.y() - 40));
    p.setPen(QColor(200, 200, 200, 160));
    p.drawText(QPointF(o.x() + (mirror() > 0 ? 44 : -54), o.y() + 4), QStringLiteral("X"));
    p.drawText(QPointF(o.x() - 4, o.y() - 44), QStringLiteral("Y"));

    // Escala de la rejilla
    p.setPen(QColor(200, 200, 200, 150));
    p.drawText(QRectF(8, height() - 22, 260, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Rejilla: %1 mm (mayor %2 mm)").arg(step).arg(major));
}

void PcbViewer::drawMachineArea(QPainter &p)
{
    // Referencia: si hay material definido, el área útil se dibuja desde el
    // origen de trabajo (suponiendo que coincide con el origen de la máquina).
    const auto &b = model_->board();
    const QPointF o = b.stockDefined ? QPointF(b.stockOrigin.x, b.stockOrigin.y) : QPointF(0, 0);
    const QRectF area(o.x(), o.y(), machine_.travelX, machine_.travelY);
    const QRectF s = worldToScreen().mapRect(area);
    QPen pen(kMachine, 1.2, Qt::DashLine);
    p.setPen(pen);
    p.setBrush(QColor(kMachine.red(), kMachine.green(), kMachine.blue(), 10));
    p.drawRect(s);
    p.setBrush(Qt::NoBrush);
    p.setPen(kMachine);
    p.drawText(s.topLeft() + QPointF(6, -6),
               QStringLiteral("Área útil %1 × %2 mm (%3) — %4")
                   .arg(machine_.travelX)
                   .arg(machine_.travelY)
                   .arg(QString::fromStdString(machine_.name),
                        b.stockDefined ? QStringLiteral("desde el origen de trabajo")
                                       : QStringLiteral("desde el origen de los archivos")));
}

void PcbViewer::drawStock(QPainter &p)
{
    const auto &b = model_->board();
    if (!b.stockDefined)
        return;
    const QRectF stock(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight);
    const QRectF s = worldToScreen().mapRect(stock);
    p.setPen(QPen(QColor(196, 160, 90), 1.2));
    p.setBrush(QColor(150, 120, 60, 30));
    p.drawRect(s);
    // Origen de trabajo: esquina inferior izquierda del material, Z=0 en el cobre
    const QPointF o = worldToScreen().map(QPointF(b.stockOrigin.x, b.stockOrigin.y));
    p.setPen(QPen(QColor(255, 255, 255, 220), 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(o, 6, 6);
    p.drawLine(o + QPointF(-10, 0), o + QPointF(10, 0));
    p.drawLine(o + QPointF(0, -10), o + QPointF(0, 10));
    p.drawText(o + QPointF(mirror() > 0 ? 10 : -120, 18), QStringLiteral("X0 Y0 (trabajo)"));
    p.setPen(QColor(220, 200, 150));
    p.drawText(QRectF(s.left(), s.bottom() + 4, std::max(260.0, s.width()), 18), Qt::AlignLeft | Qt::AlignTop,
               QStringLiteral("Material %1 × %2 × %3 mm")
                   .arg(b.stockWidth, 0, 'f', 1)
                   .arg(b.stockHeight, 0, 'f', 1)
                   .arg(b.thickness, 0, 'f', 2));
}

void PcbViewer::drawMeasurement(QPainter &p)
{
    if (measure_ == MeasureState::Idle)
        return;
    const auto t = worldToScreen();
    const QPointF a = t.map(m0_), b = t.map(m1_);
    p.setPen(QPen(kMeasure, 1.4, Qt::SolidLine));
    p.drawLine(a, b);
    p.setPen(QPen(kMeasure, 1, Qt::DotLine));
    p.drawLine(a, QPointF(b.x(), a.y()));
    p.drawLine(QPointF(b.x(), a.y()), b);
    p.setPen(QPen(kMeasure, 1.4));
    for (const QPointF &q : {a, b}) {
        p.drawLine(q + QPointF(-5, 0), q + QPointF(5, 0));
        p.drawLine(q + QPointF(0, -5), q + QPointF(0, 5));
    }
    const QString txt = measurementText();
    QFontMetrics fm(font());
    const QRectF box(b + QPointF(10, 8), QSizeF(fm.horizontalAdvance(txt) + 12, fm.height() + 6));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 180));
    p.drawRoundedRect(box, 4, 4);
    p.setPen(kMeasure);
    p.drawText(box, Qt::AlignCenter, txt);
}

QString PcbViewer::measurementText() const
{
    const double dx = m1_.x() - m0_.x(), dy = m1_.y() - m0_.y();
    return QStringLiteral("d = %1 mm   Δx = %2   Δy = %3")
        .arg(mm(std::hypot(dx, dy)), mm(dx), mm(dy));
}

void PcbViewer::drawOverlay(QPainter &p)
{
    // Indicador de la cara vista
    {
        const QString txt = side_ == ViewSide::Top ? QStringLiteral("VISTA SUPERIOR")
                                                   : QStringLiteral("VISTA INFERIOR (espejada, como vista desde abajo)");
        QFontMetrics fm(font());
        const QRectF box(width() - fm.horizontalAdvance(txt) - 24, 6, fm.horizontalAdvance(txt) + 16, fm.height() + 6);
        p.setPen(Qt::NoPen);
        p.setBrush(side_ == ViewSide::Top ? QColor(0, 120, 70, 200) : QColor(40, 90, 190, 200));
        p.drawRoundedRect(box, 4, 4);
        p.setPen(Qt::white);
        p.drawText(box, Qt::AlignCenter, txt);
    }
    const QRectF b = model_->visibleBounds();
    if (b.isNull() || b.width() <= 0)
        return;
    // Recuadro de la caja contenedora y sus dimensiones
    const QRectF s = worldToScreen().mapRect(b);
    p.setPen(QPen(QColor(255, 255, 255, 60), 1, Qt::DotLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(s);
    p.setPen(QColor(230, 230, 230, 200));
    p.drawText(QRectF(8, 6, width() - 16, 20), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("Capas visibles: %1 × %2 mm   (X %3 … %4, Y %5 … %6)")
                   .arg(mm(b.width(), 2), mm(b.height(), 2), mm(b.left(), 2), mm(b.right(), 2),
                        mm(b.top(), 2), mm(b.bottom(), 2)));
}

// ---------------------------------------------------------------------------
void PcbViewer::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    if (e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && tool_ == Tool::Pan)) {
        panning_ = true;
        lastMouse_ = e->pos();
        setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (tool_ == Tool::Measure) {
        if (e->button() == Qt::RightButton) {
            measure_ = MeasureState::Idle;
            emit measurementChanged({});
            update();
            return;
        }
        if (e->button() == Qt::LeftButton) {
            const QPointF w = toWorld(e->position());
            if (measure_ == MeasureState::Dragging) {
                m1_ = w;
                measure_ = MeasureState::Fixed;
            } else {
                m0_ = m1_ = w;
                measure_ = MeasureState::Dragging;
            }
            emit measurementChanged(measurementText());
            update();
        }
    }
}

void PcbViewer::mouseMoveEvent(QMouseEvent *e)
{
    if (panning_) {
        origin_ += QPointF(e->pos() - lastMouse_);
        lastMouse_ = e->pos();
        viewChanged();
    }
    const QPointF w = toWorld(e->position());
    emit cursorMoved(w);
    if (measure_ == MeasureState::Dragging) {
        m1_ = w;
        emit measurementChanged(measurementText());
        update();
    }
}

void PcbViewer::mouseReleaseEvent(QMouseEvent *e)
{
    if (panning_ && (e->button() == Qt::MiddleButton || e->button() == Qt::LeftButton)) {
        panning_ = false;
        setCursor(tool_ == Tool::Measure ? Qt::CrossCursor : Qt::ArrowCursor);
    }
}

void PcbViewer::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() == Qt::MiddleButton)
        fitToContent();
}

void PcbViewer::wheelEvent(QWheelEvent *e)
{
    const double steps = e->angleDelta().y() / 120.0;
    zoomAt(e->position(), std::pow(1.2, steps));
    e->accept();
}

void PcbViewer::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && measure_ != MeasureState::Idle) {
        measure_ = MeasureState::Idle;
        emit measurementChanged({});
        update();
        return;
    }
    if (e->key() == Qt::Key_Plus || e->key() == Qt::Key_Equal) {
        zoomBy(1.25);
        return;
    }
    if (e->key() == Qt::Key_Minus) {
        zoomBy(1 / 1.25);
        return;
    }
    QWidget::keyPressEvent(e);
}

void PcbViewer::leaveEvent(QEvent *)
{
    emit cursorLeft();
}

void PcbViewer::resizeEvent(QResizeEvent *)
{
    // Se conserva el encuadre del usuario; solo se ajusta antes de la primera vista.
    if (!fittedOnce_)
        fitToContent();
}

} // namespace adza::app
