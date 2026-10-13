// SPDX-License-Identifier: MIT
#include "SimulationView.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {
constexpr double kDeg = 3.14159265358979323846 / 180.0;

QColor mix(const QColor &a, const QColor &b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t);
}
} // namespace

SimulationView::SimulationView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(320, 240);
    setMouseTracking(false);
    setAttribute(Qt::WA_OpaquePaintEvent);
    cam_.yawDeg = -25;
    cam_.pitchDeg = 40;
}

void SimulationView::setProgram(std::shared_ptr<const gcode::Program> p, double w, double h, double thickness)
{
    prog_ = std::move(p);
    stockW_ = w > 0 ? w : 100;
    stockH_ = h > 0 ? h : 70;
    thickness_ = thickness > 0 ? thickness : 1.6;
    maxDepth_ = 0.05;
    if (prog_)
        maxDepth_ = std::max(maxDepth_, -prog_->minZ);
    t_ = 0;
    userMoved_ = false;
    fit();
}

void SimulationView::setTime(double s)
{
    t_ = s;
    update();
}

void SimulationView::setMode(Mode m)
{
    if (mode_ == m)
        return;
    mode_ = m;
    invalidate();
}

void SimulationView::setZScale(double s)
{
    zScale_ = std::max(1.0, s);
    if (mode_ == Mode::ThreeD)
        invalidate();
}

void SimulationView::setShowRapids(bool on)
{
    showRapids_ = on;
    invalidate();
}

void SimulationView::invalidate()
{
    dirty_ = true;
    update();
}

void SimulationView::fit()
{
    double minX = 0, minY = 0, maxX = stockW_, maxY = stockH_;
    if (prog_ && prog_->hasBounds) {
        minX = std::min(minX, prog_->minX);
        minY = std::min(minY, prog_->minY);
        maxX = std::max(maxX, prog_->maxX);
        maxY = std::max(maxY, prog_->maxY);
    }
    const double w = std::max(1.0, maxX - minX), h = std::max(1.0, maxY - minY);
    scale_ = std::min((width() - 40) / w, (height() - 60) / h);
    scale_ = std::max(scale_, 0.05);
    origin_ = QPointF(width() / 2.0 - (minX + w / 2) * scale_, height() / 2.0 + (minY + h / 2) * scale_);
    cam_.target = {minX + w / 2, minY + h / 2, 0};
    cam_.distance = std::max(w, h) * 1.9;
    invalidate();
}

bool SimulationView::map(const cam::Point3 &p, QPointF &out) const
{
    if (mode_ == Mode::Plan) {
        out = QPointF(origin_.x() + p.x * scale_, origin_.y() - p.y * scale_);
        return true;
    }
    // Solo se exageran las profundidades (bajo la superficie); la altura sobre
    // la placa se dibuja a escala real para no deformar los desplazamientos.
    return cam_.project({p.x, p.y, p.z < 0 ? p.z * zScale_ : p.z}, width(), height(), out);
}

QColor SimulationView::colorOf(const gcode::Move &m, bool done) const
{
    QColor c;
    if (m.kind == gcode::MoveKind::Rapid)
        c = done ? QColor(235, 235, 235) : QColor(140, 140, 150);
    else if (m.spindleDir == 4 && m.spindle > 0)
        c = QColor(120, 255, 90);                         // láser encendido
    else if (std::max(m.from.z, m.to.z) >= -1e-9 && std::min(m.from.z, m.to.z) >= -1e-9)
        c = QColor(255, 220, 90);                          // avance en el aire
    else
        c = mix(QColor(0, 220, 255), QColor(255, 60, 200), -std::min(m.from.z, m.to.z) / maxDepth_);
    if (!done)
        c.setAlpha(m.kind == gcode::MoveKind::Rapid ? 70 : 85);
    return c;
}

void SimulationView::drawStock(QPainter &p) const
{
    auto poly = [&](double z) {
        QPolygonF q;
        for (const auto &c : {cam::Point3{0, 0, z}, cam::Point3{stockW_, 0, z}, cam::Point3{stockW_, stockH_, z},
                              cam::Point3{0, stockH_, z}}) {
            QPointF s;
            if (!map(c, s))
                return QPolygonF();
            q << s;
        }
        return q;
    };
    p.setRenderHint(QPainter::Antialiasing, true);
    if (mode_ == Mode::ThreeD) {
        // Cantos del material con su espesor (exagerado igual que Z)
        const QPolygonF top = poly(0), bot = poly(-thickness_);
        if (top.size() == 4 && bot.size() == 4) {
            p.setPen(QPen(QColor(120, 90, 50), 1));
            p.setBrush(QColor(110, 80, 45, 200));
            for (int i = 0; i < 4; ++i) {
                QPolygonF side;
                side << top[i] << top[(i + 1) % 4] << bot[(i + 1) % 4] << bot[i];
                p.drawPolygon(side);
            }
        }
    }
    const QPolygonF top = poly(0);
    if (top.size() == 4) {
        p.setPen(QPen(QColor(205, 140, 70), 1.2));
        p.setBrush(QColor(184, 115, 51, mode_ == Mode::Plan ? 60 : 150));
        p.drawPolygon(top);
    }
    // Origen de trabajo
    QPointF o, ox, oy;
    if (map({0, 0, 0}, o) && map({10, 0, 0}, ox) && map({0, 10, 0}, oy)) {
        p.setPen(QPen(QColor(230, 70, 70), 2));
        p.drawLine(o, ox);
        p.setPen(QPen(QColor(70, 200, 90), 2));
        p.drawLine(o, oy);
        p.setPen(Qt::white);
        p.drawText(o + QPointF(4, 14), QStringLiteral("X0 Y0"));
    }
}

void SimulationView::drawMoves(QPainter &p, size_t from, size_t to, bool done) const
{
    if (!prog_)
        return;
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto &mv = prog_->moves;
    to = std::min(to, mv.size());
    QPen pen;
    pen.setCapStyle(Qt::RoundCap);
    for (size_t i = from; i < to; ++i) {
        const auto &m = mv[i];
        if (m.kind == gcode::MoveKind::Rapid && !showRapids_)
            continue;
        QPointF a, b;
        if (!map(m.from, a) || !map(m.to, b))
            continue;
        pen.setColor(colorOf(m, done));
        pen.setWidthF(m.kind == gcode::MoveKind::Rapid ? 0.8 : (done ? 1.6 : 1.1));
        pen.setStyle(m.kind == gcode::MoveKind::Rapid ? Qt::DashLine : Qt::SolidLine);
        p.setPen(pen);
        p.drawLine(a, b);
    }
}

void SimulationView::rebuildBase()
{
    const qreal dpr = devicePixelRatioF();
    const QSize px = (QSizeF(size()) * dpr).toSize();
    base_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
    base_.setDevicePixelRatio(dpr);
    base_.fill(QColor(28, 32, 38));
    {
        QPainter p(&base_);
        // Rejilla en planta (10 mm)
        if (mode_ == Mode::Plan) {
            p.setPen(QColor(45, 50, 58));
            const double step = 10 * scale_;
            if (step > 6) {
                const double x0 = std::fmod(origin_.x(), step), y0 = std::fmod(origin_.y(), step);
                for (double x = x0; x < width(); x += step)
                    p.drawLine(QPointF(x, 0), QPointF(x, height()));
                for (double y = y0; y < height(); y += step)
                    p.drawLine(QPointF(0, y), QPointF(width(), y));
            }
        }
        drawStock(p);
        if (prog_)
            drawMoves(p, 0, prog_->moves.size(), false);
    }
    done_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
    done_.setDevicePixelRatio(dpr);
    done_.fill(Qt::transparent);
    doneCount_ = 0;
    dirty_ = false;
}

void SimulationView::paintEvent(QPaintEvent *)
{
    if (dirty_ || base_.size() != (QSizeF(size()) * devicePixelRatioF()).toSize())
        rebuildBase();
    QPainter p(this);
    p.drawImage(0, 0, base_);
    if (!prog_ || prog_->moves.empty()) {
        p.setPen(QColor(200, 200, 200));
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("Sin programa.\nGenere las trayectorias y pulse «Simular» en Operaciones,\no abra un archivo de G-code."));
        return;
    }
    size_t cur = 0;
    const cam::Point3 pos = prog_->positionAt(t_, &cur);
    // Movimientos completados: [0, cur) (y el actual si ya terminó)
    size_t completed = cur;
    if (cur < prog_->moves.size() && t_ >= prog_->moves[cur].t1)
        completed = cur + 1;
    if (completed < doneCount_) {
        done_.fill(Qt::transparent);
        doneCount_ = 0;
    }
    if (completed > doneCount_) {
        QPainter dp(&done_);
        drawMoves(dp, doneCount_, completed, true);
        doneCount_ = completed;
    }
    p.drawImage(0, 0, done_);
    // Tramo en curso
    if (cur < prog_->moves.size() && completed == cur) {
        const auto &m = prog_->moves[cur];
        QPointF a, b;
        if ((m.kind != gcode::MoveKind::Rapid || showRapids_) && map(m.from, a) && map(pos, b)) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(colorOf(m, true), 1.6, m.kind == gcode::MoveKind::Rapid ? Qt::DashLine : Qt::SolidLine));
            p.drawLine(a, b);
        }
    }
    p.setRenderHint(QPainter::Antialiasing, true);
    // Pausas: dónde está la herramienta cuando el programa se detiene
    int n = 0;
    for (const auto &e : prog_->events) {
        if (e.kind != gcode::EventKind::Pause)
            continue;
        ++n;
        cam::Point3 at = e.moveIndex > 0 ? prog_->moves[std::min(e.moveIndex, prog_->moves.size()) - 1].to : cam::Point3{};
        QPointF s;
        if (!map(at, s))
            continue;
        const bool passed = t_ >= e.time;
        p.setPen(QPen(QColor(40, 30, 10), 1));
        p.setBrush(passed ? QColor(160, 120, 60) : QColor(255, 170, 40));
        p.drawEllipse(s, 9, 9);
        p.setPen(QPen(QColor(40, 30, 10), 2.2));
        p.drawLine(s + QPointF(-2.5, -4), s + QPointF(-2.5, 4));
        p.drawLine(s + QPointF(2.5, -4), s + QPointF(2.5, 4));
        p.setPen(QColor(255, 200, 120));
        p.drawText(s + QPointF(11, -6), QStringLiteral("Pausa %1").arg(n));
    }
    // Herramienta
    QPointF tool;
    if (map(pos, tool)) {
        size_t idx = std::min(cur, prog_->moves.size() - 1);
        const auto &m = prog_->moves[idx];
        const bool on = m.spindleDir != 0 && m.spindle > 0;
        if (mode_ == Mode::ThreeD) {
            QPointF top;
            if (map({pos.x, pos.y, std::max(pos.z, 0.0) + 12}, top)) {
                p.setPen(QPen(QColor(220, 220, 230), 3));
                p.drawLine(top, tool);
            }
        }
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(on ? QColor(255, 80, 60) : QColor(230, 230, 230));
        p.drawEllipse(tool, 5, 5);
    }
    // Leyenda
    p.setPen(QColor(210, 210, 210));
    p.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("X %1  Y %2  Z %3 mm").arg(pos.x, 0, 'f', 3).arg(pos.y, 0, 'f', 3).arg(pos.z, 0, 'f', 3));
    p.drawText(QRectF(8, 6, width() - 16, 18), Qt::AlignRight | Qt::AlignVCenter,
               mode_ == Mode::Plan ? QStringLiteral("PLANTA (coordenadas de trabajo)")
                                   : QStringLiteral("3D · profundidad ×%1").arg(zScale_, 0, 'f', 0));
}

void SimulationView::resizeEvent(QResizeEvent *)
{
    if (!userMoved_)
        fit();
    dirty_ = true;
}

void SimulationView::mousePressEvent(QMouseEvent *e)
{
    last_ = e->pos();
    if (mode_ == Mode::ThreeD && e->button() == Qt::LeftButton)
        drag_ = Drag::Orbit;
    else
        drag_ = Drag::Pan;
}

void SimulationView::mouseMoveEvent(QMouseEvent *e)
{
    if (drag_ == Drag::None)
        return;
    userMoved_ = true;
    const QPoint d = e->pos() - last_;
    last_ = e->pos();
    if (mode_ == Mode::Plan) {
        origin_ += d;
    } else if (drag_ == Drag::Orbit) {
        cam_.yawDeg -= d.x() * 0.4;
        cam_.pitchDeg = std::clamp(cam_.pitchDeg + d.y() * 0.4, -89.0, 89.0);
    } else {
        const double k = cam_.distance * std::tan(cam_.fovDeg * kDeg / 2) * 2 / std::max(1, height());
        const double cy = std::cos(cam_.yawDeg * kDeg), sy = std::sin(cam_.yawDeg * kDeg);
        cam_.target.x -= (cy * d.x() + sy * d.y()) * k;
        cam_.target.y -= (sy * d.x() - cy * d.y()) * k;
    }
    invalidate();
}

void SimulationView::mouseReleaseEvent(QMouseEvent *)
{
    drag_ = Drag::None;
}

void SimulationView::wheelEvent(QWheelEvent *e)
{
    userMoved_ = true;
    const double f = std::pow(1.0015, e->angleDelta().y());
    if (mode_ == Mode::Plan) {
        const QPointF c = e->position();
        origin_ = c + (origin_ - c) * f;
        scale_ *= f;
    } else {
        cam_.distance = std::clamp(cam_.distance / f, 5.0, 5000.0);
    }
    invalidate();
}

} // namespace adza::app
