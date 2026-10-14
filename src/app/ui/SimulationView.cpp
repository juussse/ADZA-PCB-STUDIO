// SPDX-License-Identifier: MIT
#include "SimulationView.h"

#include "Render3D.h"
#include "ViewCube.h"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace adza::app {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

const QColor kBg(28, 32, 38);
const QColor kFr4(222, 210, 156);       // núcleo de fibra de vidrio (más claro)
const QColor kFr4Deep(176, 164, 112);
const QColor kCopper(204, 125, 52);
const QColor kCopperBright(232, 160, 90);
const QColor kResist(26, 96, 62);       // capa protectora (pintura/resina) antes del láser

QColor mix(const QColor &a, const QColor &b, double t)
{
    t = std::clamp(t, 0.0, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t, a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t, a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

QPolygonF hull(std::vector<QPointF> pts)
{
    std::sort(pts.begin(), pts.end(), [](const QPointF &a, const QPointF &b) {
        return a.x() < b.x() || (a.x() == b.x() && a.y() < b.y());
    });
    if (pts.size() < 3)
        return QPolygonF(QVector<QPointF>(pts.begin(), pts.end()));
    auto cross = [](const QPointF &o, const QPointF &a, const QPointF &b) {
        return (a.x() - o.x()) * (b.y() - o.y()) - (a.y() - o.y()) * (b.x() - o.x());
    };
    std::vector<QPointF> h(2 * pts.size());
    size_t k = 0;
    for (size_t i = 0; i < pts.size(); ++i) {
        while (k >= 2 && cross(h[k - 2], h[k - 1], pts[i]) <= 0)
            --k;
        h[k++] = pts[i];
    }
    for (size_t i = pts.size() - 1, t = k + 1; i > 0; --i) {
        while (k >= t && cross(h[k - 2], h[k - 1], pts[i - 1]) <= 0)
            --k;
        h[k++] = pts[i - 1];
    }
    h.resize(k - 1);
    return QPolygonF(QVector<QPointF>(h.begin(), h.end()));
}

QString toolShortName(const tools::Tool &t)
{
    switch (t.type) {
    case tools::ToolType::VBit: return QStringLiteral("V %1° · punta %2").arg(t.angleDeg, 0, 'f', 0).arg(t.tipDiameter, 0, 'f', 2);
    case tools::ToolType::EndMill: return QStringLiteral("Fresa Ø%1").arg(t.diameter, 0, 'f', 2);
    case tools::ToolType::Drill: return QStringLiteral("Broca Ø%1").arg(t.diameter, 0, 'f', 2);
    case tools::ToolType::Laser: return QStringLiteral("Láser %1 mm").arg(t.tipDiameter, 0, 'f', 2);
    }
    return {};
}
} // namespace

SimulationView::SimulationView(QWidget *parent) : QWidget(parent)
{
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    cam_.yawDeg = -25;
    cam_.pitchDeg = 40;
    generic_.type = tools::ToolType::EndMill;
    generic_.diameter = 1.0;
    generic_.name = "Herramienta (desconocida)";
}

const gcode::Program *SimulationView::prog() const
{
    return current_ >= 0 && current_ < static_cast<int>(files_.size()) ? files_[static_cast<size_t>(current_)].prog.get()
                                                                      : nullptr;
}

const tools::Tool &SimulationView::tool() const
{
    if (current_ >= 0 && current_ < static_cast<int>(files_.size()) && files_[static_cast<size_t>(current_)].hasTool)
        return files_[static_cast<size_t>(current_)].tool;
    return generic_;
}

void SimulationView::setJob(const std::vector<SimFile> &files, int current, const SimBoard &board)
{
    files_ = files;
    current_ = current;
    board_ = board;
    jobUsesLaser_ = false;
    for (const auto &f : files_)
        jobUsesLaser_ |= f.hasTool && f.tool.type == tools::ToolType::Laser;
    maxDepth_ = 0.05;
    if (const auto *p = prog())
        maxDepth_ = std::max(maxDepth_, -p->minZ);
    t_ = 0;
    rebuildBase();
    if (camMode_ == CameraMode::Standard && !userMoved_)
        fit();
    invalidateLines();
}

void SimulationView::setTime(double s)
{
    t_ = s;
    if (camMode_ == CameraMode::FollowTool)
        invalidateLines();
    update();
}

void SimulationView::setMode(Mode m)
{
    if (mode_ == m)
        return;
    mode_ = m;
    invalidateLines();
}

void SimulationView::setCameraMode(CameraMode m)
{
    if (camMode_ == m)
        return;
    camMode_ = m;
    followDx_ = followDy_ = followDz_ = 0;
    followOffsetPlan_ = QPointF();
    if (m == CameraMode::FollowTool) {
        cam_.distance = 70;
        scale_ = std::max(scale_, 25.0);
    } else {
        fit();
    }
    invalidateLines();
}

void SimulationView::setZScale(double s)
{
    zScale_ = std::max(1.0, s);
    if (mode_ == Mode::ThreeD)
        invalidateLines();
}

void SimulationView::setShowRapids(bool on)
{
    showRapids_ = on;
    invalidateLines();
}

void SimulationView::setShowPaths(bool on)
{
    showPaths_ = on;
    invalidateLines();
}

void SimulationView::setMaterialRemoval(bool on)
{
    if (removal_ == on)
        return;
    removal_ = on;
    rebuildBase();
    invalidateLines();
}

void SimulationView::invalidateLines()
{
    linesDirty_ = true;
    update();
}

void SimulationView::fit()
{
    double minX = 0, minY = 0, maxX = board_.width, maxY = board_.height;
    if (const auto *p = prog(); p && p->hasBounds) {
        minX = std::min(minX, p->minX);
        minY = std::min(minY, p->minY);
        maxX = std::max(maxX, p->maxX);
        maxY = std::max(maxY, p->maxY);
    }
    const double w = std::max(1.0, maxX - minX), h = std::max(1.0, maxY - minY);
    if (camMode_ == CameraMode::Standard) {
        scale_ = std::max(0.05, std::min((width() - 40) / w, (height() - 60) / h));
        origin_ = QPointF(width() / 2.0 - (minX + w / 2) * scale_, height() / 2.0 + (minY + h / 2) * scale_);
        cam_.target = {minX + w / 2, minY + h / 2, 0};
        cam_.distance = std::max(w, h) * 1.9;
    } else {
        followDx_ = followDy_ = followDz_ = 0;
        followOffsetPlan_ = QPointF();
        cam_.distance = 70;
    }
    userMoved_ = false;
    invalidateLines();
}

bool SimulationView::map(const cam::Point3 &p, QPointF &out) const
{
    if (mode_ == Mode::Plan) {
        out = QPointF(origin_.x() + p.x * scale_, origin_.y() - p.y * scale_);
        return true;
    }
    return cam_.project({p.x, p.y, mapZ(p.z)}, width(), height(), out);
}

QColor SimulationView::lineColor(const gcode::Move &m, bool done) const
{
    QColor c;
    if (m.kind == gcode::MoveKind::Rapid)
        c = done ? QColor(235, 235, 235) : QColor(150, 150, 160);
    else if (m.spindleDir == 4 && m.spindle > 0)
        c = QColor(120, 255, 90);
    else if (std::min(m.from.z, m.to.z) >= -1e-9)
        c = QColor(255, 220, 90);
    else
        c = mix(QColor(0, 220, 255), QColor(255, 60, 200), -std::min(m.from.z, m.to.z) / maxDepth_);
    const int alpha = removal_ ? (m.kind == gcode::MoveKind::Rapid ? 55 : 70) : (done ? 255 : 85);
    c.setAlpha(m.kind == gcode::MoveKind::Rapid && !removal_ && !done ? 70 : alpha);
    return c;
}

// ---------------------------------------------------------------------------
// Material
// ---------------------------------------------------------------------------
void SimulationView::rebuildBase()
{
    for (int s = 0; s < 2; ++s)
        base_[s].reset(board_.width, board_.height, board_.thickness);
    auto apply = [&](std::array<sim::HeightMap, 2> &maps, const SimFile &f, size_t upTo) {
        if (!f.prog)
            return;
        const tools::Tool &t = f.hasTool ? f.tool : generic_;
        const int s = idx(f.side), o = 1 - s;
        const auto &mv = f.prog->moves;
        for (size_t k = 0; k < std::min(upTo, mv.size()); ++k) {
            const auto &m = mv[k];
            if (t.type == tools::ToolType::Laser ? !m.cutting() : std::min(m.from.z, m.to.z) >= 0)
                continue;
            maps[s].cut(m.from, m.to, t);
            for (int c : maps[s].newlyThrough()) {
                int i = c % maps[s].nx(), j = c / maps[s].nx();
                if (board_.flip == board::FlipAxis::AroundY)
                    i = maps[s].nx() - 1 - i;
                else
                    j = maps[s].ny() - 1 - j;
                maps[o].markThrough(i, j);
            }
        }
    };
    for (int k = 0; removal_ && k < current_ && k < static_cast<int>(files_.size()); ++k)
        apply(base_, files_[static_cast<size_t>(k)], std::numeric_limits<size_t>::max());
    cur_ = base_;
    cutUpTo_ = 0;
    partialCut_ = false;
    lastCutT_ = 0;
    // La cara que se mecaniza se pinta ya; la otra, solo si llega a verse
    const int cs = current_ >= 0 && current_ < static_cast<int>(files_.size()) ? idx(files_[static_cast<size_t>(current_)].side) : 0;
    for (int s = 0; s < 2; ++s)
        tex_[s] = QImage();
    updateTexture(cs);
}

void SimulationView::advanceMaterial()
{
    const auto *p = prog();
    if (!p || p->moves.empty() || !removal_ || current_ < 0)
        return;
    const SimFile &f = files_[static_cast<size_t>(current_)];
    const tools::Tool &t = tool();
    const int s = idx(f.side), o = 1 - s;
    size_t cur = 0;
    const cam::Point3 pos = p->positionAt(t_, &cur);
    size_t completed = cur;
    if (cur < p->moves.size() && t_ >= p->moves[cur].t1)
        completed = cur + 1;
    if (t_ < lastCutT_ - 1e-9) {
        // Hacia atrás: se parte del estado tras los archivos anteriores
        cur_ = base_;
        cutUpTo_ = 0;
        partialCut_ = false;
        for (int k = 0; k < 2; ++k)
            tex_[k] = QImage();      // se regenera entera
    }
    lastCutT_ = t_;
    auto cut = [&](const cam::Point3 &a, const cam::Point3 &b, const gcode::Move &m) {
        if (t.type == tools::ToolType::Laser ? !m.cutting() : std::min(a.z, b.z) >= 0)
            return;
        cur_[s].cut(a, b, t);
        for (int c : cur_[s].newlyThrough()) {
            int i = c % cur_[s].nx(), j = c / cur_[s].nx();
            if (board_.flip == board::FlipAxis::AroundY)
                i = cur_[s].nx() - 1 - i;
            else
                j = cur_[s].ny() - 1 - j;
            cur_[o].markThrough(i, j);
        }
    };
    for (size_t k = cutUpTo_; k < completed; ++k)
        cut(p->moves[k].from, p->moves[k].to, p->moves[k]);
    cutUpTo_ = std::max(cutUpTo_, completed);
    partialCut_ = false;
    if (cur < p->moves.size() && completed == cur) {
        cut(p->moves[cur].from, pos, p->moves[cur]);
        partialCut_ = true;
    }
    if (tex_[s].isNull() || cur_[s].dirty())
        updateTexture(s);
}

QRgb SimulationView::cellColor(int side, int i, int j) const
{
    const sim::HeightMap &m = cur_[side];
    const float z = m.at(i, j);
    if (z <= -m.thickness() + 1e-4)
        return qRgba(0, 0, 0, 0);                     // atravesado
    const bool hasCopper = side == 0 ? board_.copperOnTop : board_.copperOnBottom;
    QColor c;
    if (hasCopper && z > -board_.copper + 1e-4) {
        if (jobUsesLaser_)
            c = m.exposed(i, j) ? kCopperBright : kResist;
        else
            c = kCopper;
        // Borde del cobre junto a un corte: más oscuro, para que las ranuras
        // finas (0,1–0,2 mm) se distingan también con la placa entera a la vista
        const float lim = static_cast<float>(-board_.copper + 1e-4);
        auto cutAt = [&](int a, int b) {
            return a >= 0 && b >= 0 && a < m.nx() && b < m.ny() && m.at(a, b) <= lim;
        };
        if (cutAt(i - 1, j) || cutAt(i + 1, j) || cutAt(i, j - 1) || cutAt(i, j + 1))
            c = c.darker(185);
    } else {
        c = mix(kFr4, kFr4Deep, -z / m.thickness());
    }
    // Relieve: luz desde arriba a la izquierda
    auto h = [&](int a, int b) {
        a = std::clamp(a, 0, m.nx() - 1);
        b = std::clamp(b, 0, m.ny() - 1);
        return static_cast<double>(m.at(a, b));
    };
    const double slope = (h(i - 1, j) - h(i + 1, j)) + (h(i, j + 1) - h(i, j - 1));
    const double shade = std::clamp(1.0 + slope * 0.12 / m.cell(), 0.55, 1.35);
    return qRgb(std::min(255, static_cast<int>(c.red() * shade)), std::min(255, static_cast<int>(c.green() * shade)),
                std::min(255, static_cast<int>(c.blue() * shade)));
}

void SimulationView::updateTexture(int side)
{
    sim::HeightMap &m = cur_[side];
    if (m.nx() == 0)
        return;
    int i0 = 0, j0 = 0, i1 = m.nx() - 1, j1 = m.ny() - 1;
    if (tex_[side].isNull() || tex_[side].width() != m.nx() || tex_[side].height() != m.ny()) {
        tex_[side] = QImage(m.nx(), m.ny(), QImage::Format_ARGB32_Premultiplied);
    } else if (m.dirty()) {
        m.dirtyRect(i0, j0, i1, j1);
        i0 = std::max(0, i0 - 1), j0 = std::max(0, j0 - 1);
        i1 = std::min(m.nx() - 1, i1 + 1), j1 = std::min(m.ny() - 1, j1 + 1);
    }
    const bool full = i0 == 0 && j0 == 0 && i1 == m.nx() - 1 && j1 == m.ny() - 1;
    for (int j = j0; j <= j1; ++j) {
        auto *row = reinterpret_cast<QRgb *>(tex_[side].scanLine(m.ny() - 1 - j));
        for (int i = i0; i <= i1; ++i)
            row[i] = cellColor(side, i, j);
    }
    // Pirámide de mínimos para la malla 3D
    if (full || mips_[side].empty())
        buildMinMips(m, mips_[side]);
    else
        updateMinMips(m, mips_[side], i0, j0, i1, j1);
    m.clearDirty();
}

// ---------------------------------------------------------------------------
// 3D de verdad (z-buffer por software)
// ---------------------------------------------------------------------------
void SimulationView::render3D(QPainter &p, const cam::Point3 &pos, size_t completed, bool toolOn)
{
    const int s = current_ >= 0 && current_ < static_cast<int>(files_.size()) ? idx(files_[static_cast<size_t>(current_)].side) : 0;
    const int o = 1 - s;
    for (int k : {s, o})
        if (tex_[k].isNull() || cur_[k].dirty())
            updateTexture(k);
    BoardShade b;
    b.map[0] = &cur_[s];
    b.map[1] = &cur_[o];
    b.tex[0] = &tex_[s];
    b.tex[1] = &tex_[o];
    b.width = board_.width;
    b.height = board_.height;
    b.thickness = board_.thickness;
    b.copper = board_.copper;
    b.zScale = zScale_;
    b.copperTop = s == 0 ? board_.copperOnTop : board_.copperOnBottom;
    b.copperBottom = s == 0 ? board_.copperOnBottom : board_.copperOnTop;
    b.mirrorX = board_.flip == board::FlipAxis::AroundY;

    // Mientras se reproduce o se gira la vista se dibuja a menor resolución
    const double rs = (interactive_ || drag_ != Drag::None) ? 0.6 : 1.0;
    OrbitCamera cam = cam_;
    r3d_.begin(static_cast<int>(width() * rs), static_cast<int>(height() * rs), cam, kBg.rgb());
    r3d_.addBoard(b, {mips_[s], mips_[o]});

    // Trayectorias (líneas 3D con prueba de profundidad)
    if (const auto *pr = prog(); pr && showPaths_) {
        for (size_t k = 0; k < pr->moves.size(); ++k) {
            const auto &m = pr->moves[k];
            if (m.kind == gcode::MoveKind::Rapid && !showRapids_)
                continue;
            const QColor c = lineColor(m, k < completed);
            r3d_.addLine({m.from.x, m.from.y, mapZ(m.from.z)}, {m.to.x, m.to.y, mapZ(m.to.z)}, c.rgb(),
                         static_cast<float>(c.alphaF()), m.kind == gcode::MoveKind::Rapid);
        }
    }
    // Ejes en el origen de trabajo
    r3d_.addLine({0, 0, 0.01}, {10, 0, 0.01}, qRgb(230, 70, 70), 1);
    r3d_.addLine({0, 0, 0.01}, {0, 10, 0.01}, qRgb(70, 200, 90), 1);

    // Herramienta: solo la forma geométrica, translúcida. Lo que queda bajo la
    // superficie se estira con la misma exageración que la placa.
    if (prog()) {
        const tools::Tool &t = tool();
        const double shank = std::max(3.175, t.diameter) / 2;
        auto part = [&](double h0, double h1, double r0, double r1, QRgb col, float a) {
            // trocear en la superficie (z real = 0)
            const double hs = -pos.z;
            auto piece = [&](double a0, double a1) {
                if (a1 <= a0 + 1e-9)
                    return;
                auto rAt = [&](double h) { return h1 > h0 ? r0 + (r1 - r0) * (h - h0) / (h1 - h0) : r0; };
                const double z0 = mapZ(pos.z + a0), z1 = mapZ(pos.z + a1);
                r3d_.addFrustum({pos.x, pos.y, 0}, z0, z1, rAt(a0), rAt(a1), col, a);
            };
            if (hs > h0 && hs < h1) {
                piece(h0, hs);
                piece(hs, h1);
            } else {
                piece(h0, h1);
            }
        };
        const QRgb steel = qRgb(170, 200, 235);
        const float alpha = 0.5f;
        switch (t.type) {
        case tools::ToolType::VBit: {
            const double half = std::tan(std::clamp(t.angleDeg, 5.0, 170.0) / 2 * 3.14159265358979323846 / 180);
            const double hc = (shank - t.tipDiameter / 2) / std::max(half, 1e-3);
            part(0, hc, t.tipDiameter / 2, shank, steel, alpha);
            part(hc, hc + 20, shank, shank, steel, alpha);
            break;
        }
        case tools::ToolType::EndMill: {
            const double r = t.diameter / 2, fl = std::max(2.0, t.fluteLength);
            part(0, fl, r, r, steel, alpha);
            if (r < shank) {
                part(fl, fl + 1.5, r, shank, steel, alpha);
                part(fl + 1.5, fl + 20, shank, shank, steel, alpha);
            } else {
                part(fl, fl + 20, r, r, steel, alpha);
            }
            break;
        }
        case tools::ToolType::Drill: {
            const double r = t.diameter / 2, tip = r / std::tan(59 * 3.14159265358979323846 / 180), fl = std::max(4.0, t.fluteLength);
            part(0, tip, 0, r, steel, alpha);
            part(tip, fl, r, r, steel, alpha);
            part(fl, fl + 1.5, r, shank, steel, alpha);
            part(fl + 1.5, fl + 20, shank, shank, steel, alpha);
            break;
        }
        case tools::ToolType::Laser: {
            const double z0 = mapZ(pos.z);
            r3d_.addBox({pos.x, pos.y, 0}, 16.5, 16.5, z0 + 25, z0 + 60, qRgb(120, 125, 140), 0.4f);
            if (toolOn)
                r3d_.addFrustum({pos.x, pos.y, 0}, z0, z0 + 25, std::max(0.05, t.tipDiameter / 2), 1.2, qRgb(170, 120, 255), 0.55f, false);
            break;
        }
        }
    }
    const QImage &img = r3d_.finish(b);
    if (rs < 1.0) {
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.drawImage(QRectF(0, 0, width(), height()), img);
    } else {
        p.drawImage(0, 0, img);
    }

    // Rótulo de la herramienta solo si su punta se ve
    Render3D::RV tip;
    if (prog() && r3d_.project({pos.x, pos.y, mapZ(pos.z)}, tip)) {
        const int x = static_cast<int>(tip.sx), y = static_cast<int>(tip.sy);
        const bool visible = x >= 0 && y >= 0 && x < img.width() && y < img.height() && r3d_.depthAt(x, y) <= tip.iw * 1.02f;
        if (visible) {
            p.setPen(QColor(240, 240, 240));
            p.drawText(QPointF(tip.sx / rs + 14, tip.sy / rs + 14), toolShortName(tool()));
        }
    }
}

// ---------------------------------------------------------------------------
// Dibujo
// ---------------------------------------------------------------------------
void SimulationView::drawBoard(QPainter &p)
{
    const int s = current_ >= 0 && current_ < static_cast<int>(files_.size()) ? idx(files_[static_cast<size_t>(current_)].side) : 0;
    const double W = board_.width, H = board_.height;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (mode_ == Mode::Plan) {
        QPointF a, b;
        map({0, H, 0}, a);
        map({W, 0, 0}, b);
        const QRectF r(a, b);
        p.fillRect(r.adjusted(-2, -2, 2, 2), QColor(0, 0, 0, 80));
        if (tex_[s].isNull() || cur_[s].dirty())
            updateTexture(s);
        if (!tex_[s].isNull())
            p.drawImage(r, tex_[s]);
    }
}

void SimulationView::drawLines(QPainter &p, size_t from, size_t to, bool done) const
{
    const auto *pr = prog();
    if (!pr)
        return;
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto &mv = pr->moves;
    to = std::min(to, mv.size());
    const QRectF view = QRectF(rect()).adjusted(-50, -50, 50, 50);
    QPen pen;
    pen.setCapStyle(Qt::RoundCap);
    for (size_t i = from; i < to; ++i) {
        const auto &m = mv[i];
        if (m.kind == gcode::MoveKind::Rapid && !showRapids_)
            continue;
        QPointF a, b;
        if (!map(m.from, a) || !map(m.to, b))
            continue;
        if (!view.contains(a) && !view.contains(b) && !view.intersects(QRectF(a, b).normalized().adjusted(-1, -1, 1, 1)))
            continue;
        pen.setColor(lineColor(m, done));
        pen.setWidthF(m.kind == gcode::MoveKind::Rapid ? 0.8 : (done ? 1.6 : 1.1));
        pen.setStyle(m.kind == gcode::MoveKind::Rapid ? Qt::DashLine : Qt::SolidLine);
        p.setPen(pen);
        p.drawLine(a, b);
    }
}

void SimulationView::drawToolPlan(QPainter &p, const cam::Point3 &pos, bool on)
{
    const tools::Tool &t = tool();
    QPointF c;
    map(pos, c);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double depth = std::max(0.0, -pos.z);
    double rCut;
    switch (t.type) {
    case tools::ToolType::VBit: rCut = sim::toolRadiusAt(t, depth); break;
    case tools::ToolType::Laser: rCut = t.tipDiameter / 2; break;
    default: rCut = t.diameter / 2; break;
    }
    if (t.type == tools::ToolType::Laser) {
        if (on) {
            QRadialGradient g(c, 14);
            g.setColorAt(0, QColor(170, 120, 255, 230));
            g.setColorAt(1, QColor(120, 60, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(c, 14, 14);
        }
        p.setPen(QPen(QColor(200, 180, 255), 1.5));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, std::max(3.0, rCut * scale_), std::max(3.0, rCut * scale_));
        p.drawLine(c + QPointF(-9, 0), c + QPointF(9, 0));
        p.drawLine(c + QPointF(0, -9), c + QPointF(0, 9));
    } else {
        // Vástago (contorno) y diámetro que corta (relleno)
        const double rs = std::max(t.diameter, 3.175) / 2 * scale_;
        p.setPen(QPen(QColor(220, 220, 230, 160), 1, Qt::DashLine));
        p.setBrush(QColor(200, 205, 215, 40));
        p.drawEllipse(c, rs, rs);
        const double r = std::max(3.5, rCut * scale_);
        p.setPen(QPen(Qt::black, 1));
        p.setBrush(on ? QColor(255, 90, 60) : QColor(235, 235, 235));
        p.drawEllipse(c, r, r);
        if (t.type == tools::ToolType::VBit) {     // aspa de la V
            p.setPen(QPen(Qt::black, 1));
            p.drawLine(c + QPointF(-r * 0.7, -r * 0.7), c + QPointF(r * 0.7, r * 0.7));
        }
    }
    p.setPen(QColor(240, 240, 240));
    p.drawText(c + QPointF(12, -10), toolShortName(t));
}

void SimulationView::updateFollow(const cam::Point3 &pos)
{
    if (camMode_ != CameraMode::FollowTool)
        return;
    if (mode_ == Mode::ThreeD) {
        cam_.target = {pos.x + followDx_, pos.y + followDy_, mapZ(pos.z) + followDz_};
    } else {
        origin_ = QPointF(width() / 2.0 - pos.x * scale_, height() / 2.0 + pos.y * scale_) + followOffsetPlan_;
    }
}

void SimulationView::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.fillRect(rect(), kBg);
    const auto *pr = prog();
    size_t cur = 0;
    cam::Point3 pos{0, 0, 0};
    if (pr && !pr->moves.empty())
        pos = pr->positionAt(t_, &cur);
    updateFollow(pos);
    advanceMaterial();

    if (mode_ == Mode::ThreeD) {
        size_t completed = cur;
        bool on = false;
        if (pr && !pr->moves.empty()) {
            if (cur < pr->moves.size() && t_ >= pr->moves[cur].t1)
                completed = cur + 1;
            const auto &m = pr->moves[std::min(cur, pr->moves.size() - 1)];
            on = m.spindleDir != 0 && m.spindle > 0;
        }
        render3D(p, pos, completed, on);
        viewcube::paint(p, cam_, viewcube::area());
        p.setPen(QColor(210, 210, 210));
        if (pr && !pr->moves.empty())
            p.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
                       QStringLiteral("X %1  Y %2  Z %3 mm").arg(pos.x, 0, 'f', 3).arg(pos.y, 0, 'f', 3).arg(pos.z, 0, 'f', 3));
        else
            p.drawText(rect(), Qt::AlignCenter, QStringLiteral("Sin programa."));
        QString mode = QStringLiteral("3D · profundidad ×%1").arg(zScale_, 0, 'f', 0);
        if (camMode_ == CameraMode::FollowTool)
            mode += QStringLiteral(" · cámara siguiendo la herramienta");
        p.drawText(QRectF(8, 6, width() - 16, 18), Qt::AlignRight | Qt::AlignVCenter, mode);
        return;
    }

    // Rejilla (planta)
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
    drawBoard(p);

    // Origen de trabajo
    {
        QPointF o, ox, oy;
        if (map({0, 0, 0}, o) && map({10, 0, 0}, ox) && map({0, 10, 0}, oy)) {
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(QColor(230, 70, 70), 2));
            p.drawLine(o, ox);
            p.setPen(QPen(QColor(70, 200, 90), 2));
            p.drawLine(o, oy);
            p.setPen(Qt::white);
            p.drawText(o + QPointF(4, 14), QStringLiteral("X0 Y0"));
        }
    }

    if (!pr || pr->moves.empty()) {
        p.setPen(QColor(200, 200, 200));
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("Sin programa.\nGenere las trayectorias y pulse «Simular» en Operaciones,\no abra un archivo de G-code."));
        if (mode_ == Mode::ThreeD)
            viewcube::paint(p, cam_, viewcube::area());
        return;
    }
    size_t completed = cur;
    if (cur < pr->moves.size() && t_ >= pr->moves[cur].t1)
        completed = cur + 1;

    // Trayectorias
    if (showPaths_) {
        const bool cache = camMode_ == CameraMode::Standard;
        if (cache) {
            const qreal dpr = devicePixelRatioF();
            const QSize px = (QSizeF(size()) * dpr).toSize();
            if (linesDirty_ || lines_.size() != px) {
                lines_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
                lines_.setDevicePixelRatio(dpr);
                lines_.fill(Qt::transparent);
                QPainter lp(&lines_);
                drawLines(lp, 0, pr->moves.size(), false);
                done_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
                done_.setDevicePixelRatio(dpr);
                done_.fill(Qt::transparent);
                doneCount_ = 0;
                linesDirty_ = false;
            }
            p.drawImage(0, 0, lines_);
            if (!removal_) {
                if (completed < doneCount_) {
                    done_.fill(Qt::transparent);
                    doneCount_ = 0;
                }
                if (completed > doneCount_) {
                    QPainter dp(&done_);
                    drawLines(dp, doneCount_, completed, true);
                    doneCount_ = completed;
                }
                p.drawImage(0, 0, done_);
            }
        } else {
            drawLines(p, 0, pr->moves.size(), false);
            if (!removal_)
                drawLines(p, 0, completed, true);
        }
    }

    // Herramienta
    const auto &m = pr->moves[std::min(cur, pr->moves.size() - 1)];
    drawToolPlan(p, pos, m.spindleDir != 0 && m.spindle > 0);

    if (mode_ == Mode::ThreeD)
        viewcube::paint(p, cam_, viewcube::area());
    p.setPen(QColor(210, 210, 210));
    p.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
               QStringLiteral("X %1  Y %2  Z %3 mm").arg(pos.x, 0, 'f', 3).arg(pos.y, 0, 'f', 3).arg(pos.z, 0, 'f', 3));
    QString mode = mode_ == Mode::Plan ? QStringLiteral("PLANTA") : QStringLiteral("3D · profundidad ×%1").arg(zScale_, 0, 'f', 0);
    if (camMode_ == CameraMode::FollowTool)
        mode += QStringLiteral(" · cámara siguiendo la herramienta");
    p.drawText(QRectF(8, 6, width() - 16, 18), Qt::AlignRight | Qt::AlignVCenter, mode);
}

void SimulationView::resizeEvent(QResizeEvent *)
{
    if (!userMoved_ && camMode_ == CameraMode::Standard)
        fit();
    linesDirty_ = true;
}

void SimulationView::mousePressEvent(QMouseEvent *e)
{
    double yaw, pitch;
    if (mode_ == Mode::ThreeD && e->button() == Qt::LeftButton
        && viewcube::pick(cam_, viewcube::area(), e->position(), yaw, pitch)) {
        cam_.yawDeg = yaw;
        cam_.pitchDeg = pitch;
        userMoved_ = true;
        drag_ = Drag::None;
        invalidateLines();
        return;
    }
    last_ = e->pos();
    drag_ = mode_ == Mode::ThreeD && e->button() == Qt::LeftButton ? Drag::Orbit : Drag::Pan;
}

void SimulationView::mouseMoveEvent(QMouseEvent *e)
{
    if (drag_ == Drag::None)
        return;
    userMoved_ = true;
    const QPoint d = e->pos() - last_;
    last_ = e->pos();
    if (mode_ == Mode::Plan) {
        if (camMode_ == CameraMode::FollowTool)
            followOffsetPlan_ += d;
        else
            origin_ += d;
    } else if (drag_ == Drag::Orbit) {
        // En «seguir la herramienta» el giro es alrededor de la herramienta
        cam_.yawDeg -= d.x() * 0.4;
        cam_.pitchDeg = std::clamp(cam_.pitchDeg + d.y() * 0.4, -89.0, 89.0);
    } else {
        const double k = cam_.distance * std::tan(cam_.fovDeg * kDeg / 2) * 2 / std::max(1, height());
        const double cy = std::cos(cam_.yawDeg * kDeg), sy = std::sin(cam_.yawDeg * kDeg);
        const double dx = -(cy * d.x() + sy * d.y()) * k, dy = -(sy * d.x() - cy * d.y()) * k;
        if (camMode_ == CameraMode::FollowTool) {
            followDx_ += dx;
            followDy_ += dy;
        } else {
            cam_.target.x += dx;
            cam_.target.y += dy;
        }
    }
    invalidateLines();
}

void SimulationView::mouseReleaseEvent(QMouseEvent *)
{
    drag_ = Drag::None;
    update();   // vuelve a la resolución completa
}

void SimulationView::wheelEvent(QWheelEvent *e)
{
    userMoved_ = true;
    const double f = std::pow(1.0015, e->angleDelta().y());
    if (mode_ == Mode::Plan) {
        if (camMode_ == CameraMode::FollowTool) {
            scale_ *= f;
            followOffsetPlan_ *= f;
        } else {
            const QPointF c = e->position();
            origin_ = c + (origin_ - c) * f;
            scale_ *= f;
        }
    } else {
        cam_.distance = std::clamp(cam_.distance / f, 2.0, 5000.0);
    }
    invalidateLines();
}

} // namespace adza::app
