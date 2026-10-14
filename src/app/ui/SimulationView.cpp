// SPDX-License-Identifier: MIT
#include "SimulationView.h"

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
const QColor kSteel(196, 200, 206);
const QColor kCarbide(150, 154, 160);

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
    for (int j = j0; j <= j1; ++j) {
        auto *row = reinterpret_cast<QRgb *>(tex_[side].scanLine(m.ny() - 1 - j));
        for (int i = i0; i <= i1; ++i)
            row[i] = cellColor(side, i, j);
    }
    m.clearDirty();
    texSmallDirty_[side] = true;
}

// ---------------------------------------------------------------------------
// Dibujo
// ---------------------------------------------------------------------------
void SimulationView::drawBoard(QPainter &p)
{
    const int s = current_ >= 0 && current_ < static_cast<int>(files_.size()) ? idx(files_[static_cast<size_t>(current_)].side) : 0;
    const int o = 1 - s;
    const double W = board_.width, H = board_.height, T = board_.thickness;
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
        return;
    }
    // 3D: caras visibles de la placa
    auto texFor = [&](int side) -> const QImage & {
        if (tex_[side].isNull() || cur_[side].dirty())
            updateTexture(side);
        if (texSmallDirty_[side] || texSmall_[side].isNull()) {
            const QImage &src = tex_[side];
            texSmall_[side] = src.width() > 2048 || src.height() > 2048
                                  ? src.scaled(2048, 2048, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                                  : src;
            texSmallDirty_[side] = false;
        }
        return texSmall_[side];
    };
    const Vec3 cp = cam_.position();
    const double zb = mapZ(-T);
    auto proj = [&](double x, double y, double z, QPointF &q) { return cam_.project({x, y, z}, width(), height(), q); };
    auto quad = [&](std::array<Vec3, 4> v, QPolygonF &poly) {
        poly.clear();
        for (const auto &c : v) {
            QPointF q;
            if (!proj(c.x, c.y, c.z, q))
                return false;
            poly << q;
        }
        return true;
    };
    // Cara con textura, en mosaico: así se dibuja aunque parte de la placa quede
    // detrás de la cámara (cámara cercana que sigue a la herramienta).
    auto texturedFace = [&](double z, const QImage &img) {
        if (img.isNull())
            return;
        const int n = camMode_ == CameraMode::FollowTool ? 16 : 1;
        for (int ty = 0; ty < n; ++ty) {
            for (int tx = 0; tx < n; ++tx) {
                const double xa = W * tx / n, xb = W * (tx + 1) / n;
                const double ya = H * (n - ty - 1) / n, yb = H * (n - ty) / n;   // fila 0 de la imagen = Y máxima
                QPolygonF dst;
                if (!quad({Vec3{xa, yb, z}, Vec3{xb, yb, z}, Vec3{xb, ya, z}, Vec3{xa, ya, z}}, dst))
                    continue;
                if (!dst.boundingRect().intersects(QRectF(rect())))
                    continue;
                const QRectF src(img.width() * double(tx) / n, img.height() * double(ty) / n, img.width() / double(n),
                                 img.height() / double(n));
                QPolygonF s;
                s << QPointF(0, 0) << QPointF(src.width(), 0) << QPointF(src.width(), src.height()) << QPointF(0, src.height());
                QTransform tr;
                if (!QTransform::quadToQuad(s, dst, tr))
                    continue;
                p.save();
                p.setRenderHint(QPainter::Antialiasing, false);   // sin costuras entre mosaicos
                p.setTransform(tr, true);
                // Cada mosaico se solapa medio píxel con sus vecinos
                const QRectF srcX = src.adjusted(-0.5, -0.5, 0.5, 0.5).intersected(QRectF(img.rect()));
                p.drawImage(QRectF(srcX.left() - src.left(), srcX.top() - src.top(), srcX.width(), srcX.height()), img, srcX);
                p.restore();
            }
        }
    };
    const bool copperTopFace = s == 0 ? board_.copperOnTop : board_.copperOnBottom;
    const bool copperBotFace = s == 0 ? board_.copperOnBottom : board_.copperOnTop;
    if (cp.z < zb) {
        // Desde abajo: la otra cara, vista en espejo según el eje de volteo
        const QImage &img = texFor(o);
        texturedFace(zb, board_.flip == board::FlipAxis::AroundY ? img.flipped(Qt::Horizontal) : img.flipped(Qt::Vertical));
    }
    struct Side {
        std::array<Vec3, 4> q;
        Vec3 n, p0;
    };
    const Side sides[] = {
        {{Vec3{0, 0, 0}, Vec3{W, 0, 0}, Vec3{W, 0, zb}, Vec3{0, 0, zb}}, {0, -1, 0}, {0, 0, 0}},
        {{Vec3{W, 0, 0}, Vec3{W, H, 0}, Vec3{W, H, zb}, Vec3{W, 0, zb}}, {1, 0, 0}, {W, 0, 0}},
        {{Vec3{W, H, 0}, Vec3{0, H, 0}, Vec3{0, H, zb}, Vec3{W, H, zb}}, {0, 1, 0}, {W, H, 0}},
        {{Vec3{0, H, 0}, Vec3{0, 0, 0}, Vec3{0, 0, zb}, Vec3{0, H, zb}}, {-1, 0, 0}, {0, H, 0}},
    };
    p.setRenderHint(QPainter::Antialiasing, true);
    for (const auto &sd : sides) {
        const double d = sd.n.x * (cp.x - sd.p0.x) + sd.n.y * (cp.y - sd.p0.y);
        if (d <= 0)
            continue;
        QPolygonF poly;
        if (!quad(sd.q, poly))
            continue;
        p.setPen(QPen(kFr4Deep.darker(140), 1));
        p.setBrush(kFr4.darker(sd.n.x != 0 ? 112 : 100));
        p.drawPolygon(poly);
        // Cobre: una línea en cada cara que lo tiene (en el espesor real se vería igual de fino)
        p.setPen(QPen(kCopper, 3, Qt::SolidLine, Qt::FlatCap));
        if (copperTopFace)
            p.drawLine(poly[0], poly[1]);
        if (copperBotFace)
            p.drawLine(poly[2], poly[3]);
    }
    if (cp.z > 0)
        texturedFace(0, texFor(s));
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

void SimulationView::drawTool(QPainter &p, const cam::Point3 &pos, bool on)
{
    if (mode_ == Mode::Plan) {
        drawToolPlan(p, pos, on);
        return;
    }
    const tools::Tool &t = tool();
    const double tipZ = mapZ(pos.z);
    const Vec3 cp = cam_.position();
    struct Solid {
        double h0, h1, r0, r1;
        QColor c;
        int flutes = 0;          ///< hélices dibujadas
        double alpha = 1.0;
    };
    std::vector<Solid> solids;
    const double shank = std::max(3.175, t.diameter) / 2;
    double top = 0;
    switch (t.type) {
    case tools::ToolType::VBit: {
        const double half = std::tan(std::clamp(t.angleDeg, 5.0, 170.0) / 2 * kDeg);
        const double hc = (shank - t.tipDiameter / 2) / std::max(half, 1e-3);
        solids.push_back({0, std::min(hc, 30.0), t.tipDiameter / 2, shank, kCarbide});
        solids.push_back({hc, hc + 14, shank, shank, kSteel});
        solids.push_back({hc + 14, hc + 16, shank + 0.7, shank + 0.7, QColor(200, 40, 40)});   // anillo de tope
        solids.push_back({hc + 16, hc + 26, shank, shank, kSteel});
        top = hc + 26;
        break;
    }
    case tools::ToolType::EndMill: {
        const double r = t.diameter / 2, fl = std::max(2.0, t.fluteLength);
        solids.push_back({0, fl, r, r, kCarbide, 3});
        if (r < shank)
            solids.push_back({fl, fl + 1.5, r, shank, kCarbide});
        const double b = fl + (r < shank ? 1.5 : 0);
        solids.push_back({b, b + 10, shank, shank, kSteel});
        solids.push_back({b + 10, b + 12, shank + 0.7, shank + 0.7, QColor(40, 110, 220)});
        solids.push_back({b + 12, b + 22, shank, shank, kSteel});
        top = b + 22;
        break;
    }
    case tools::ToolType::Drill: {
        const double r = t.diameter / 2, tip = r / std::tan(59 * kDeg), fl = std::max(4.0, t.fluteLength);
        solids.push_back({0, tip, 0.0, r, kCarbide});
        solids.push_back({tip, fl, r, r, kCarbide, 2});
        solids.push_back({fl, fl + 1.5, r, shank, kCarbide});
        solids.push_back({fl + 1.5, fl + 11.5, shank, shank, kSteel});
        solids.push_back({fl + 11.5, fl + 13.5, shank + 0.7, shank + 0.7, QColor(40, 170, 80)});
        solids.push_back({fl + 13.5, fl + 23.5, shank, shank, kSteel});
        top = fl + 23.5;
        break;
    }
    case tools::ToolType::Laser:
        break;
    }
    // Pinza y husillo (semitransparentes para no tapar el corte)
    if (t.type != tools::ToolType::Laser) {
        solids.push_back({top - 6, top + 6, 8, 8, QColor(210, 214, 220), 0, 0.9});
        solids.push_back({top + 6, top + 50, 26, 26, QColor(60, 64, 72), 0, 0.35});
    }
    auto ring = [&](double h, double r, std::vector<QPointF> &out) {
        for (int k = 0; k < 24; ++k) {
            const double a = 2 * kPi * k / 24;
            QPointF q;
            if (cam_.project({pos.x + r * std::cos(a), pos.y + r * std::sin(a), tipZ + h}, width(), height(), q))
                out.push_back(q);
        }
        if (r <= 1e-6) {
            QPointF q;
            if (cam_.project({pos.x, pos.y, tipZ + h}, width(), height(), q))
                out.push_back(q);
        }
    };
    // --- Ocultación por la placa --------------------------------------------
    // QPainter no tiene búfer de profundidad: cada tramo de la herramienta se
    // trocea en los planos de la placa (superficie y cara inferior) y, si la
    // placa queda entre la cámara y ese tramo, se dibuja recortado por fuera
    // de la silueta de la placa.
    const double W = board_.width, H = board_.height, zb = mapZ(-board_.thickness);
    auto behindBoard = [&](const Vec3 &P) {
        // ¿El segmento cámara → P atraviesa la caja de la placa? (método de las franjas)
        double t0 = 0, t1 = 1;
        const double o[3] = {cp.x, cp.y, cp.z}, d[3] = {P.x - cp.x, P.y - cp.y, P.z - cp.z};
        const double lo[3] = {0, 0, zb}, hi[3] = {W, H, 0};
        for (int k = 0; k < 3; ++k) {
            if (std::fabs(d[k]) < 1e-12) {
                if (o[k] < lo[k] || o[k] > hi[k])
                    return false;
                continue;
            }
            double ta = (lo[k] - o[k]) / d[k], tb = (hi[k] - o[k]) / d[k];
            if (ta > tb)
                std::swap(ta, tb);
            t0 = std::max(t0, ta);
            t1 = std::min(t1, tb);
            if (t0 > t1)
                return false;
        }
        return t1 > 1e-6 && t0 < 1 - 1e-6;
    };
    QPainterPath outsideBoard;
    {
        std::vector<QPointF> corners;
        bool ok = true;
        for (double x : {0.0, W})
            for (double y : {0.0, H})
                for (double z : {0.0, zb}) {
                    QPointF q;
                    ok &= cam_.project({x, y, z}, width(), height(), q);
                    corners.push_back(q);
                }
        if (ok) {
            QPainterPath all, sil;
            all.addRect(QRectF(rect()).adjusted(-10, -10, 10, 10));
            sil.addPolygon(hull(corners));
            sil.closeSubpath();
            outsideBoard = all.subtracted(sil);
        }
    }
    auto drawMaybeHidden = [&](const Vec3 &probe, const std::function<void()> &draw) {
        if (!outsideBoard.isEmpty() && behindBoard(probe)) {
            p.save();
            p.setClipPath(outsideBoard, Qt::IntersectClip);
            draw();
            p.restore();
        } else {
            draw();
        }
    };
    {
        // Trocear en z = 0 y z = fondo de la placa
        std::vector<Solid> sliced;
        for (const Solid &sd : solids) {
            std::vector<double> cuts{sd.h0, sd.h1};
            for (double zc : {0.0, zb}) {
                const double hc = zc - tipZ;
                if (hc > sd.h0 + 1e-9 && hc < sd.h1 - 1e-9)
                    cuts.push_back(hc);
            }
            std::sort(cuts.begin(), cuts.end());
            for (size_t k = 0; k + 1 < cuts.size(); ++k) {
                Solid s2 = sd;
                auto rAt = [&](double h) { return sd.h1 > sd.h0 ? sd.r0 + (sd.r1 - sd.r0) * (h - sd.h0) / (sd.h1 - sd.h0) : sd.r0; };
                s2.h0 = cuts[k];
                s2.h1 = cuts[k + 1];
                s2.r0 = rAt(s2.h0);
                s2.r1 = rAt(s2.h1);
                sliced.push_back(s2);
            }
        }
        solids = std::move(sliced);
    }

    // Orden: lo más alejado de la cámara primero
    std::vector<size_t> order(solids.size());
    for (size_t k = 0; k < order.size(); ++k)
        order[k] = k;
    const bool above = cp.z > tipZ;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return above ? solids[a].h0 < solids[b].h0 : solids[a].h0 > solids[b].h0; });
    p.setRenderHint(QPainter::Antialiasing, true);
    for (size_t k : order) {
        const Solid &sd = solids[k];
        drawMaybeHidden(Vec3{pos.x, pos.y, tipZ + (sd.h0 + sd.h1) / 2}, [&] {
        std::vector<QPointF> pts;
        ring(sd.h0, sd.r0, pts);
        ring(sd.h1, sd.r1, pts);
        if (pts.size() < 3)
            return;
        const QPolygonF poly = hull(pts);
        const QRectF br = poly.boundingRect();
        QLinearGradient g(br.topLeft(), br.topRight());
        QColor c0 = sd.c.lighter(135), c1 = sd.c, c2 = sd.c.darker(170);
        for (QColor *c : {&c0, &c1, &c2})
            c->setAlphaF(sd.alpha);
        g.setColorAt(0, c1);
        g.setColorAt(0.3, c0);
        g.setColorAt(1, c2);
        QColor edge = sd.c.darker(220);
        edge.setAlphaF(sd.alpha);
        p.setPen(QPen(edge, 1));
        p.setBrush(g);
        p.drawPolygon(poly);
        // Hélices de corte (fresa recta y broca)
        if (sd.flutes > 0) {
            const double pitch = std::max(1.0, sd.r0 * 6);
            p.setPen(QPen(sd.c.darker(200), 1.2));
            for (int f = 0; f < sd.flutes; ++f) {
                QPolygonF line;
                for (double h = sd.h0; h <= sd.h1 + 1e-9; h += (sd.h1 - sd.h0) / 24) {
                    const double a = 2 * kPi * (f / double(sd.flutes) + h / pitch);
                    const double x = pos.x + sd.r0 * std::cos(a), y = pos.y + sd.r0 * std::sin(a);
                    // solo la mitad que mira a la cámara
                    if ((x - pos.x) * (cp.x - pos.x) + (y - pos.y) * (cp.y - pos.y) < 0) {
                        if (line.size() > 1)
                            p.drawPolyline(line);
                        line.clear();
                        continue;
                    }
                    QPointF q;
                    if (cam_.project({x, y, tipZ + h}, width(), height(), q))
                        line << q;
                }
                if (line.size() > 1)
                    p.drawPolyline(line);
            }
        }
        });
    }
    if (t.type == tools::ToolType::Laser) {
        // Módulo láser (caja con aletas) a unos 25 mm del foco y su haz
        const double h0 = 25, h1 = 70, a = 16.5;
        std::array<Vec3, 8> v = {Vec3{-a, -a, h0}, Vec3{a, -a, h0}, Vec3{a, a, h0}, Vec3{-a, a, h0},
                                 Vec3{-a, -a, h1}, Vec3{a, -a, h1}, Vec3{a, a, h1}, Vec3{-a, a, h1}};
        struct F {
            std::array<int, 4> i;
            Vec3 n;
        };
        const F faces[] = {{{0, 1, 5, 4}, {0, -1, 0}}, {{1, 2, 6, 5}, {1, 0, 0}}, {{2, 3, 7, 6}, {0, 1, 0}},
                           {{3, 0, 4, 7}, {-1, 0, 0}}, {{4, 5, 6, 7}, {0, 0, 1}}, {{3, 2, 1, 0}, {0, 0, -1}}};
        for (const F &f : faces) {
            const Vec3 c{pos.x + f.n.x * a, pos.y + f.n.y * a, tipZ + (f.n.z > 0 ? h1 : f.n.z < 0 ? h0 : (h0 + h1) / 2)};
            if (f.n.x * (cp.x - c.x) + f.n.y * (cp.y - c.y) + f.n.z * (cp.z - c.z) <= 0)
                continue;
            QPolygonF poly;
            bool ok = true;
            for (int i : f.i) {
                QPointF q;
                ok &= cam_.project({pos.x + v[i].x, pos.y + v[i].y, tipZ + v[i].z}, width(), height(), q);
                poly << q;
            }
            if (!ok)
                continue;
            drawMaybeHidden(c, [&] {
            p.setPen(QPen(QColor(20, 20, 24, 160), 1));
            p.setBrush(f.n.z > 0 ? QColor(70, 72, 80, 150) : QColor(45, 47, 54, 150));   // semitransparente: no tapa la placa
            p.drawPolygon(poly);
            if (f.n.z == 0) {   // aletas de refrigeración
                p.setPen(QPen(QColor(95, 98, 108), 1));
                for (int k = 1; k < 7; ++k) {
                    const double fz = h0 + (h1 - h0) * k / 7.0;
                    QPointF q0, q1;
                    const Vec3 &A = v[f.i[0]], &B = v[f.i[1]];
                    if (cam_.project({pos.x + A.x, pos.y + A.y, tipZ + fz}, width(), height(), q0)
                        && cam_.project({pos.x + B.x, pos.y + B.y, tipZ + fz}, width(), height(), q1))
                        p.drawLine(q0, q1);
                }
            }
            });
        }
        QPointF q0, q1;
        if (on && cam_.project({pos.x, pos.y, tipZ + h0}, width(), height(), q0)
            && cam_.project({pos.x, pos.y, tipZ}, width(), height(), q1)
            && !behindBoard(Vec3{pos.x, pos.y, tipZ + 1})) {
            p.setPen(QPen(QColor(140, 90, 255, 90), 6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(q0, q1);
            p.setPen(QPen(QColor(210, 190, 255), 1.5));
            p.drawLine(q0, q1);
            QRadialGradient g(q1, 10);
            g.setColorAt(0, QColor(230, 210, 255, 240));
            g.setColorAt(1, QColor(140, 90, 255, 0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(q1, 10, 10);
        }
    }
    QPointF lab;
    if (cam_.project({pos.x, pos.y, tipZ}, width(), height(), lab) && !behindBoard(Vec3{pos.x, pos.y, std::max(tipZ, 0.0) + 1})) {
        p.setPen(QColor(240, 240, 240));
        p.drawText(lab + QPointF(14, 14), toolShortName(t));
    }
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
    drawTool(p, pos, m.spindleDir != 0 && m.spindle > 0);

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
