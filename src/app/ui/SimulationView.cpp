// SPDX-License-Identifier: MIT
#include "SimulationView.h"

#include <QThread>
#include <QtConcurrent/QtConcurrentMap>
#include "Theme.h"

#include "Render3D.h"
#include "ViewCube.h"

#include <QLinearGradient>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace adza::app {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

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
    detailTimer_ = new QTimer(this);
    detailTimer_->setSingleShot(true);
    detailTimer_->setInterval(140);
    connect(detailTimer_, &QTimer::timeout, this, &SimulationView::refreshDetail);
}

int SimulationView::currentSide() const
{
    return current_ >= 0 && current_ < static_cast<int>(files_.size()) ? idx(files_[static_cast<size_t>(current_)].side)
                                                                      : idx(defaultSide_);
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
    scheduleDetail();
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
    scheduleDetail();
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
    scheduleDetail();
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
    scheduleDetail();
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
    detail_ = Detail{};
    scheduleDetail();
    // Las texturas se rehacen al pintar (y solo la cara que se vea): una vista oculta no gasta nada
    for (int s = 0; s < 2; ++s)
        tex_[s] = QImage();
    update();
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
        detail_.valid = false;       // el detalle se rehace con el estado nuevo
        detail_.wanted = QRectF();
        scheduleDetail();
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
        if (detail_.valid)
            detailCut(s, a, b, t);
    };
    for (size_t k = cutUpTo_; k < completed; ++k)
        cut(p->moves[k].from, p->moves[k].to, p->moves[k]);
    cutUpTo_ = std::max(cutUpTo_, completed);
    partialCut_ = false;
    if (cur < p->moves.size() && completed == cur) {
        cut(p->moves[cur].from, pos, p->moves[cur]);
        partialCut_ = true;
        partialTo_ = pos;
    }
    if (tex_[s].isNull() || cur_[s].dirty())
        updateTexture(s);
    if (detail_.valid && detail_.map.dirty())
        updateDetailTexture();
}

QRgb SimulationView::cellColor(const sim::HeightMap &m, bool hasCopper, int i, int j) const
{
    const int nx = m.nx(), ny = m.ny();
    const float z = m.at(i, j);
    const float T = static_cast<float>(m.thickness());
    if (z <= -T + 1e-4f)
        return qRgba(0, 0, 0, 0);                     // atravesado
    float r, g, b;
    const float lim = static_cast<float>(-board_.copper + 1e-4);
    if (hasCopper && z > lim) {
        const QColor &c = jobUsesLaser_ ? (m.exposed(i, j) ? kCopperBright : kResist) : kCopper;
        r = c.red(), g = c.green(), b = c.blue();
        // Borde del cobre junto a un corte: más oscuro, para que las ranuras
        // finas (0,1–0,2 mm) se distingan también con la placa entera a la vista
        auto cutAt = [&](int a, int bb) { return a >= 0 && bb >= 0 && a < nx && bb < ny && m.at(a, bb) <= lim; };
        if (cutAt(i - 1, j) || cutAt(i + 1, j) || cutAt(i, j - 1) || cutAt(i, j + 1)) {
            r /= 1.85f, g /= 1.85f, b /= 1.85f;
        }
    } else {
        const float t = std::clamp(-z / T, 0.0f, 1.0f);
        r = kFr4.red() + (kFr4Deep.red() - kFr4.red()) * t;
        g = kFr4.green() + (kFr4Deep.green() - kFr4.green()) * t;
        b = kFr4.blue() + (kFr4Deep.blue() - kFr4.blue()) * t;
    }
    // Relieve: luz desde arriba a la izquierda
    auto h = [&](int a, int bb) { return m.at(std::clamp(a, 0, nx - 1), std::clamp(bb, 0, ny - 1)); };
    const float slope = (h(i - 1, j) - h(i + 1, j)) + (h(i, j + 1) - h(i, j - 1));
    const float shade = std::clamp(1.0f + slope * 0.12f / static_cast<float>(m.cell()), 0.55f, 1.35f);
    return qRgb(std::min(255, static_cast<int>(r * shade)), std::min(255, static_cast<int>(g * shade)),
                std::min(255, static_cast<int>(b * shade)));
}

void SimulationView::fillTexture(const sim::HeightMap &m, bool copper, QImage &img, int i0, int j0, int i1, int j1) const
{
    // Igual que cellColor() pero recorriendo los datos directamente y por bandas en
    // varios hilos: con 2,5 millones de celdas es lo que más tarda al cargar un trabajo.
    const int nx = m.nx(), ny = m.ny();
    const float *z = m.data();
    const uint8_t *ex = m.exposedData();
    const float T = static_cast<float>(m.thickness());
    const float through = -T + 1e-4f;
    const float lim = static_cast<float>(-board_.copper + 1e-4);
    const float k = 0.12f / static_cast<float>(m.cell());
    const QColor cu = kCopper, cuB = kCopperBright, rs = kResist;
    const float fr[3] = {float(kFr4.red()), float(kFr4.green()), float(kFr4.blue())};
    const float fd[3] = {float(kFr4Deep.red() - kFr4.red()), float(kFr4Deep.green() - kFr4.green()),
                         float(kFr4Deep.blue() - kFr4.blue())};
    const bool laser = jobUsesLaser_;
    auto rows = [&](int ja, int jb) {
        for (int j = ja; j <= jb; ++j) {
            auto *row = reinterpret_cast<QRgb *>(img.scanLine(ny - 1 - j));
            const float *zr = z + static_cast<size_t>(j) * nx;
            const float *zu = j + 1 < ny ? zr + nx : zr;   // j+1 (recortado)
            const float *zd = j > 0 ? zr - nx : zr;        // j−1 (recortado)
            const uint8_t *er = ex ? ex + static_cast<size_t>(j) * nx : nullptr;
            for (int i = i0; i <= i1; ++i) {
                const float v = zr[i];
                if (v <= through) {
                    row[i] = qRgba(0, 0, 0, 0);
                    continue;
                }
                const int il = i > 0 ? i - 1 : i, ir = i + 1 < nx ? i + 1 : i;
                float r, g, b;
                if (copper && v > lim) {
                    const QColor &c = laser ? ((er && er[i]) ? cuB : rs) : cu;
                    r = c.red(), g = c.green(), b = c.blue();
                    const bool edge = (i > 0 && zr[i - 1] <= lim) || (i + 1 < nx && zr[i + 1] <= lim)
                                      || (j > 0 && zd[i] <= lim) || (j + 1 < ny && zu[i] <= lim);
                    if (edge)
                        r /= 1.85f, g /= 1.85f, b /= 1.85f;
                } else {
                    const float t = std::clamp(-v / T, 0.0f, 1.0f);
                    r = fr[0] + fd[0] * t, g = fr[1] + fd[1] * t, b = fr[2] + fd[2] * t;
                }
                const float slope = (zr[il] - zr[ir]) + (zu[i] - zd[i]);
                const float shade = std::clamp(1.0f + slope * k, 0.55f, 1.35f);
                row[i] = qRgb(std::min(255, static_cast<int>(r * shade)), std::min(255, static_cast<int>(g * shade)),
                              std::min(255, static_cast<int>(b * shade)));
            }
        }
    };
    const long long cells = static_cast<long long>(i1 - i0 + 1) * (j1 - j0 + 1);
    const int threads = std::max(1, std::min(QThread::idealThreadCount(), 8));
    if (cells < 200000 || threads == 1) {
        rows(j0, j1);
        return;
    }
    QList<QPair<int, int>> bands;
    const int n = j1 - j0 + 1, per = (n + threads - 1) / threads;
    for (int a = j0; a <= j1; a += per)
        bands << qMakePair(a, std::min(j1, a + per - 1));
    QtConcurrent::blockingMap(bands, [&](const QPair<int, int> &bd) { rows(bd.first, bd.second); });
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
    fillTexture(m, faceCopper(side), tex_[side], i0, j0, i1, j1);
    m.clearDirty();
    texSmallDirty_[side] = true;
}

// ---------------------------------------------------------------------------
// Detalle fino de la zona a la vista
// ---------------------------------------------------------------------------
void SimulationView::scheduleDetail()
{
    if (detailTimer_)
        detailTimer_->start();
}

bool SimulationView::wantedDetail(int &face, int &k, QRectF &region, QPointF &focus) const
{
    const auto *pr = prog();
    if (!removal_ || !pr || cur_[0].nx() == 0)
        return false;
    const int s = currentSide();
    const double c = cur_[0].cell();
    const double Wm = cur_[0].nx() * c, Hm = cur_[0].ny() * c;
    double ppc = 0;   // píxeles por celda normal (la más cercana a la vista)
    if (mode_ == Mode::Plan) {
        face = s;
        ppc = scale_ * c;
        const QRectF vis(QPointF(-origin_.x() / scale_, (origin_.y() - height()) / scale_),
                         QPointF((width() - origin_.x()) / scale_, origin_.y() / scale_));
        region = vis.intersected(QRectF(0, 0, Wm, Hm));
        focus = vis.center();
    } else {
        const Vec3 cp = cam_.position();
        const double zb = mapZ(-board_.thickness);
        double zp;
        if (cp.z > 0) {
            face = s;
            zp = 0;
        } else if (cp.z < zb) {
            face = 1 - s;
            zp = zb;
        } else {
            return false;    // de canto: no se ve ninguna cara
        }
        auto norm = [](Vec3 a) {
            const double l = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
            return l > 1e-12 ? Vec3{a.x / l, a.y / l, a.z / l} : Vec3{0, 0, 1};
        };
        const Vec3 f = norm({cam_.target.x - cp.x, cam_.target.y - cp.y, cam_.target.z - cp.z});
        Vec3 up{0, 0, 1};
        if (std::fabs(f.z) > 0.999)
            up = {0, 1, 0};
        const Vec3 r = norm({f.y * up.z - f.z * up.y, f.z * up.x - f.x * up.z, f.x * up.y - f.y * up.x});
        const Vec3 u{r.y * f.z - r.z * f.y, r.z * f.x - r.x * f.z, r.x * f.y - r.y * f.x};
        const double focal = (height() / 2.0) / std::tan(cam_.fovDeg * kDeg / 2.0);
        // Cara vista desde abajo: coordenadas en espejo
        auto toFace = [&](double x, double y) {
            if (face == s)
                return QPointF(x, y);
            return board_.flip == board::FlipAxis::AroundY ? QPointF(Wm - x, y) : QPointF(x, Hm - y);
        };
        auto hit = [&](double sx, double sy, QPointF &q, double &pp) {
            const double a = (sx - width() / 2.0) / focal, b = (height() / 2.0 - sy) / focal;
            const Vec3 d{f.x + r.x * a + u.x * b, f.y + r.y * a + u.y * b, f.z + r.z * a + u.z * b};
            if (std::fabs(d.z) < 1e-9)
                return false;
            const double t = (zp - cp.z) / d.z;
            if (t <= 0)
                return false;
            q = toFace(cp.x + d.x * t, cp.y + d.y * t);
            pp = focal / t * c;
            return true;
        };
        double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
        constexpr int GX = 16, GY = 12;
        for (int gy = 0; gy <= GY; ++gy)
            for (int gx = 0; gx <= GX; ++gx) {
                QPointF q;
                double pp;
                if (!hit(width() * double(gx) / GX, height() * double(gy) / GY, q, pp))
                    continue;
                if (q.x() < -2 || q.y() < -2 || q.x() > Wm + 2 || q.y() > Hm + 2 || pp < 1.2)
                    continue;
                ppc = std::max(ppc, pp);
                x0 = std::min(x0, q.x()), y0 = std::min(y0, q.y());
                x1 = std::max(x1, q.x()), y1 = std::max(y1, q.y());
            }
        if (x1 < x0)
            return false;
        // Las muestras son una rejilla: se agranda un poco para cubrir sus huecos
        const double mx = (x1 - x0) * 0.08 + c * 4, my = (y1 - y0) * 0.08 + c * 4;
        region = QRectF(QPointF(x0 - mx, y0 - my), QPointF(x1 + mx, y1 + my)).intersected(QRectF(0, 0, Wm, Hm));
        double pp;
        if (!hit(width() / 2.0, height() / 2.0, focus, pp))
            focus = region.center();
    }
    if (ppc < 1.2 || region.isEmpty())
        return false;
    // Al menos el doble de resolución; más si se ve muy de cerca
    k = 2;
    while (k < 8 && ppc / k > 1.5 && c / (k * 2) >= 0.005)
        k *= 2;
    focus = QPointF(std::clamp(focus.x(), region.left(), region.right()), std::clamp(focus.y(), region.top(), region.bottom()));
    return true;
}

namespace {
/// Recorta la zona alrededor de `focus` para no pasar de `maxCells` celdas.
QRectF limitCells(const QRectF &r, const QPointF &focus, double cell, double maxCells)
{
    const double cells = (r.width() / cell) * (r.height() / cell);
    if (cells <= maxCells)
        return r;
    const double f = std::sqrt(maxCells / cells);
    const double w = r.width() * f, h = r.height() * f;
    const double x = std::clamp(focus.x() - w / 2, r.left(), r.right() - w);
    const double y = std::clamp(focus.y() - h / 2, r.top(), r.bottom() - h);
    return QRectF(x, y, w, h);
}
} // namespace

void SimulationView::refreshDetail()
{
    int face = 0, k = 1;
    QRectF region;
    QPointF focus;
    if (!wantedDetail(face, k, region, focus)) {
        if (detail_.valid || detail_.map.nx() > 0) {
            detail_ = Detail{};
            update();
        }
        return;
    }
    const double c = cur_[0].cell(), dc = c / k;
    const double maxCells = std::clamp(2.0 * width() * height(), 600'000.0, 3'000'000.0);
    region = limitCells(region, focus, dc, maxCells);
    if (detail_.valid && detail_.face == face && detail_.k == k) {
        const QRectF have(detail_.x0, detail_.y0, detail_.w, detail_.h);
        const QRectF in = have.intersected(region);
        const double cover = region.width() * region.height() > 0 ? in.width() * in.height() / (region.width() * region.height()) : 1;
        // Ya cubierta (o es la misma petición que no se pudo cubrir mejor)
        if (cover > 0.97 || detail_.wanted == region)
            return;
    }
    // Con margen alrededor: así no hay que rehacerla a cada paso de la herramienta
    const double Wm = cur_[0].nx() * c, Hm = cur_[0].ny() * c;
    QRectF big = region.adjusted(-region.width() * 0.3, -region.height() * 0.3, region.width() * 0.3, region.height() * 0.3)
                     .intersected(QRectF(0, 0, Wm, Hm));
    big = limitCells(big, focus, dc, maxCells);
    rebuildDetail(face, k, big.united(region));
    detail_.wanted = region;
    update();
}

void SimulationView::rebuildDetail(int face, int k, QRectF region)
{
    const sim::HeightMap &base = cur_[face];
    const double c = base.cell(), dc = c / k;
    // Alineada con las celdas normales
    const double x0 = std::floor(region.left() / c) * c, y0 = std::floor(region.top() / c) * c;
    const double x1 = std::min(base.nx() * c, std::ceil(region.right() / c) * c);
    const double y1 = std::min(base.ny() * c, std::ceil(region.bottom() / c) * c);
    const int nx = std::max(1, static_cast<int>(std::lround((x1 - x0) / dc)));
    const int ny = std::max(1, static_cast<int>(std::lround((y1 - y0) / dc)));
    detail_ = Detail{};
    detail_.face = face;
    detail_.k = k;
    detail_.x0 = x0;
    detail_.y0 = y0;
    // Un pelo menos que nx·dc para que reset() no añada una celda por redondeo
    detail_.map.reset((nx - 1e-6) * dc, (ny - 1e-6) * dc, board_.thickness, dc);
    detail_.mirror.reset((nx - 1e-6) * dc, (ny - 1e-6) * dc, board_.thickness, dc);
    detail_.w = detail_.map.nx() * dc;
    detail_.h = detail_.map.ny() * dc;
    detail_.valid = true;
    // Se vuelve a simular todo lo hecho hasta ahora, solo en esta zona
    auto skip = [](const tools::Tool &t, const gcode::Move &m, const cam::Point3 &a, const cam::Point3 &b) {
        return t.type == tools::ToolType::Laser ? !m.cutting() : std::min(a.z, b.z) >= 0;
    };
    for (int f = 0; f < current_ && f < static_cast<int>(files_.size()); ++f) {
        const SimFile &sf = files_[static_cast<size_t>(f)];
        if (!sf.prog)
            continue;
        const tools::Tool &t = sf.hasTool ? sf.tool : generic_;
        for (const auto &m : sf.prog->moves)
            if (!skip(t, m, m.from, m.to))
                detailCut(idx(sf.side), m.from, m.to, t);
    }
    if (const auto *p = prog()) {
        const tools::Tool &t = tool();
        const int s = currentSide();
        for (size_t i = 0; i < cutUpTo_ && i < p->moves.size(); ++i) {
            const auto &m = p->moves[i];
            if (!skip(t, m, m.from, m.to))
                detailCut(s, m.from, m.to, t);
        }
        if (partialCut_ && cutUpTo_ < p->moves.size()) {
            const auto &m = p->moves[cutUpTo_];
            if (!skip(t, m, m.from, partialTo_))
                detailCut(s, m.from, partialTo_, t);
        }
    }
    detail_.tex = QImage();
    updateDetailTexture();
}

void SimulationView::detailCut(int side, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &t)
{
    Detail &d = detail_;
    if (side == d.face) {
        d.map.cut({a.x - d.x0, a.y - d.y0, a.z}, {b.x - d.x0, b.y - d.y0, b.z}, t);
        return;
    }
    // Desde la otra cara solo importa lo que la atraviesa (taladros, contorno)
    const double c = cur_[0].cell();
    const bool aroundY = board_.flip == board::FlipAxis::AroundY;
    const double mx0 = aroundY ? cur_[0].nx() * c - (d.x0 + d.w) : d.x0;
    const double my0 = aroundY ? d.y0 : cur_[0].ny() * c - (d.y0 + d.h);
    d.mirror.cut({a.x - mx0, a.y - my0, a.z}, {b.x - mx0, b.y - my0, b.z}, t);
    const int nx = d.mirror.nx(), ny = d.mirror.ny();
    for (int cell : d.mirror.newlyThrough()) {
        const int i = cell % nx, j = cell / nx;
        d.map.markThrough(aroundY ? nx - 1 - i : i, aroundY ? j : ny - 1 - j);
    }
}

void SimulationView::updateDetailTexture()
{
    sim::HeightMap &m = detail_.map;
    if (m.nx() == 0)
        return;
    int i0 = 0, j0 = 0, i1 = m.nx() - 1, j1 = m.ny() - 1;
    if (detail_.tex.isNull()) {
        detail_.tex = QImage(m.nx(), m.ny(), QImage::Format_ARGB32_Premultiplied);
    } else if (m.dirty()) {
        m.dirtyRect(i0, j0, i1, j1);
        i0 = std::max(0, i0 - 1), j0 = std::max(0, j0 - 1);
        i1 = std::min(m.nx() - 1, i1 + 1), j1 = std::min(m.ny() - 1, j1 + 1);
    }
    fillTexture(m, faceCopper(detail_.face), detail_.tex, i0, j0, i1, j1);
    m.clearDirty();
}

// ---------------------------------------------------------------------------
// Dibujo
// ---------------------------------------------------------------------------
void SimulationView::drawBoard(QPainter &p)
{
    const int s = currentSide();
    const int o = 1 - s;
    if (cur_[0].nx() == 0)
        return;
    // La imagen cubre las celdas completas (un pelo más que la placa si no es múltiplo)
    const double c = cur_[0].cell();
    const double Wm = cur_[0].nx() * c, Hm = cur_[0].ny() * c;
    const double W = board_.width, H = board_.height, T = board_.thickness;
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    if (mode_ == Mode::Plan) {
        QPointF a, b;
        map({0, H, 0}, a);
        map({W, 0, 0}, b);
        p.fillRect(QRectF(a, b).adjusted(-2, -2, 2, 2), QColor(0, 0, 0, 80));
        if (tex_[s].isNull() || cur_[s].dirty())
            updateTexture(s);
        map({0, Hm, 0}, a);
        map({Wm, 0, 0}, b);
        if (!tex_[s].isNull())
            p.drawImage(QRectF(a, b), tex_[s]);
        // Detalle fino de la zona a la vista
        if (detail_.valid && detail_.face == s && !detail_.tex.isNull()) {
            map({detail_.x0, detail_.y0 + detail_.h, 0}, a);
            map({detail_.x0 + detail_.w, detail_.y0, 0}, b);
            p.drawImage(QRectF(a, b), detail_.tex);
        }
        return;
    }
    // 3D: caras visibles de la placa
    auto texFor = [&](int side) -> const QImage & {
        if (tex_[side].isNull() || cur_[side].dirty())
            updateTexture(side);
        if (texSmallDirty_[side] || texSmall_[side].isNull()) {
            // De lejos basta una imagen más pequeña; de cerca se pone encima el detalle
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
    auto quad = [&](std::array<Vec3, 4> v, QPolygonF &poly) {
        poly.clear();
        for (const auto &q : v) {
            QPointF pt;
            if (!cam_.project(q, width(), height(), pt))
                return false;
            poly << pt;
        }
        return true;
    };
    // Imagen sobre un rectángulo del plano z, en mosaico si la cámara está cerca:
    // así se dibuja aunque parte quede detrás de la cámara.
    auto texturedRect = [&](double z, const QImage &img, double wx0, double wy0, double wx1, double wy1) {
        if (img.isNull())
            return;
        const int n = camMode_ == CameraMode::FollowTool ? 16 : 1;
        for (int ty = 0; ty < n; ++ty) {
            for (int tx = 0; tx < n; ++tx) {
                const double xa = wx0 + (wx1 - wx0) * tx / n, xb = wx0 + (wx1 - wx0) * (tx + 1) / n;
                // fila 0 de la imagen = Y máxima
                const double ya = wy0 + (wy1 - wy0) * (n - ty - 1) / n, yb = wy0 + (wy1 - wy0) * (n - ty) / n;
                QPolygonF dst;
                if (!quad({Vec3{xa, yb, z}, Vec3{xb, yb, z}, Vec3{xb, ya, z}, Vec3{xa, ya, z}}, dst))
                    continue;
                if (!dst.boundingRect().intersects(QRectF(rect())))
                    continue;
                const QRectF src(img.width() * double(tx) / n, img.height() * double(ty) / n, img.width() / double(n),
                                 img.height() / double(n));
                QPolygonF sq;
                sq << QPointF(0, 0) << QPointF(src.width(), 0) << QPointF(src.width(), src.height()) << QPointF(0, src.height());
                QTransform tr;
                if (!QTransform::quadToQuad(sq, dst, tr))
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
    const bool aroundY = board_.flip == board::FlipAxis::AroundY;
    auto flipped = [&](const QImage &img) { return aroundY ? img.flipped(Qt::Horizontal) : img.flipped(Qt::Vertical); };
    const bool detailOk = detail_.valid && !detail_.tex.isNull();
    if (cp.z < zb) {
        // Desde abajo: la otra cara, vista en espejo según el eje de volteo
        texturedRect(zb, flipped(texFor(o)), 0, 0, Wm, Hm);
        if (detailOk && detail_.face == o) {
            const double x0 = aroundY ? Wm - detail_.x0 - detail_.w : detail_.x0;
            const double y0 = aroundY ? detail_.y0 : Hm - detail_.y0 - detail_.h;
            texturedRect(zb, flipped(detail_.tex), x0, y0, x0 + detail_.w, y0 + detail_.h);
        }
    }
    const bool copperTopFace = faceCopper(s), copperBotFace = faceCopper(o);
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
    if (cp.z > 0) {
        texturedRect(0, texFor(s), 0, 0, Wm, Hm);
        if (detailOk && detail_.face == s)
            texturedRect(0, detail_.tex, detail_.x0, detail_.y0, detail_.x0 + detail_.w, detail_.y0 + detail_.h);
    }
}

void SimulationView::drawTool3D(QPainter &p, const cam::Point3 &pos, bool on)
{
    // Herramienta: solo la forma geométrica, translúcida. Lo que queda bajo la
    // superficie se estira con la misma exageración que la placa (y la placa lo tapa).
    const tools::Tool &t = tool();
    const double shank = std::max(3.175, t.diameter) / 2;
    struct Part {
        double h0, h1, r0, r1;
    };
    std::vector<Part> parts;
    switch (t.type) {
    case tools::ToolType::VBit: {
        const double half = std::tan(std::clamp(t.angleDeg, 5.0, 170.0) / 2 * kDeg);
        const double hc = (shank - t.tipDiameter / 2) / std::max(half, 1e-3);
        parts.push_back({0, hc, t.tipDiameter / 2, shank});
        parts.push_back({hc, hc + 20, shank, shank});
        break;
    }
    case tools::ToolType::EndMill: {
        const double r = t.diameter / 2, fl = std::max(2.0, t.fluteLength);
        parts.push_back({0, fl, r, r});
        if (r < shank) {
            parts.push_back({fl, fl + 1.5, r, shank});
            parts.push_back({fl + 1.5, fl + 20, shank, shank});
        } else {
            parts.push_back({fl, fl + 20, r, r});
        }
        break;
    }
    case tools::ToolType::Drill: {
        const double r = t.diameter / 2, tip = r / std::tan(59 * kDeg), fl = std::max(4.0, t.fluteLength);
        parts.push_back({0, tip, 0, r});
        parts.push_back({tip, fl, r, r});
        parts.push_back({fl, fl + 1.5, r, shank});
        parts.push_back({fl + 1.5, fl + 20, shank, shank});
        break;
    }
    case tools::ToolType::Laser: break;
    }
    const double tipZ = mapZ(pos.z);
    // Rectángulo de pantalla que ocupa (solo ahí se dibuja)
    const double rMax = t.type == tools::ToolType::Laser ? 17.0 : shank + 0.5;
    const double zTop = t.type == tools::ToolType::Laser ? tipZ + 61 : mapZ(pos.z + (parts.empty() ? 1 : parts.back().h1)) + 1;
    QRectF box;
    bool behind = false;
    for (double x : {pos.x - rMax, pos.x + rMax})
        for (double y : {pos.y - rMax, pos.y + rMax})
            for (double z : {tipZ - 1, zTop}) {
                QPointF q;
                if (!cam_.project({x, y, z}, width(), height(), q)) {
                    behind = true;
                    continue;
                }
                box = box.isNull() ? QRectF(q, QSizeF(0.01, 0.01)) : box.united(QRectF(q, QSizeF(0.01, 0.01)));
            }
    QRect clip = behind || box.isNull() ? rect() : box.toAlignedRect().adjusted(-2, -2, 2, 2).intersected(rect());
    if (clip.isEmpty())
        return;
    r3d_.begin(width(), height(), cam_, clip);
    // La placa como caja que solo escribe profundidad: tapa la herramienta píxel a píxel
    const double c = cur_[0].nx() > 0 ? cur_[0].cell() : 0;
    r3d_.addOccluderBox(0, 0, std::max(board_.width, cur_[0].nx() * c), std::max(board_.height, cur_[0].ny() * c),
                        mapZ(-board_.thickness), 0);
    const QRgb steel = qRgb(170, 200, 235);
    const float alpha = 0.5f;
    for (size_t k = 0; k < parts.size(); ++k) {
        const Part &pt = parts[k];
        // Se trocea en la superficie (z real = 0) para estirar solo lo de abajo
        const double hs = -pos.z;
        auto rAt = [&](double h) { return pt.h1 > pt.h0 ? pt.r0 + (pt.r1 - pt.r0) * (h - pt.h0) / (pt.h1 - pt.h0) : pt.r0; };
        auto piece = [&](double a0, double a1, bool capB, bool capT) {
            if (a1 <= a0 + 1e-9)
                return;
            r3d_.addFrustum({pos.x, pos.y, 0}, mapZ(pos.z + a0), mapZ(pos.z + a1), rAt(a0), rAt(a1), steel, alpha, capB, capT);
        };
        const bool first = k == 0, last = k + 1 == parts.size();
        if (hs > pt.h0 && hs < pt.h1) {
            piece(pt.h0, hs, first, false);
            piece(hs, pt.h1, false, last);
        } else {
            piece(pt.h0, pt.h1, first, last);
        }
    }
    if (t.type == tools::ToolType::Laser) {
        r3d_.addBox({pos.x, pos.y, 0}, 16.5, 16.5, tipZ + 25, tipZ + 60, qRgb(120, 125, 140), 0.4f);
        if (on)
            r3d_.addFrustum({pos.x, pos.y, 0}, tipZ, tipZ + 25, std::max(0.05, t.tipDiameter / 2), 1.2, qRgb(170, 120, 255), 0.55f,
                            false, false);
    }
    const QImage &img = r3d_.finish();
    p.drawImage(clip.topLeft(), img);

    // Rótulo solo si la herramienta se ve justo encima de la superficie
    Render3D::RV a;
    if (r3d_.project({pos.x, pos.y, std::max(tipZ, 0.0) + 0.3}, a)) {
        const int x = static_cast<int>(a.sx), y = static_cast<int>(a.sy);
        if (r3d_.depthAt(x, y) <= a.iw * 1.0005f) {
            p.setPen(QColor(240, 240, 240));
            p.drawText(QPointF(a.sx + clip.x() + 14, a.sy + clip.y() + 14), toolShortName(t));
        }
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

void SimulationView::setLive(bool on)
{
    if (live_ == on)
        return;
    live_ = on;
    if (on && removal_)
        setMaterialRemoval(false);
    invalidateLines();
}

void SimulationView::setLivePosition(const cam::Point3 &p, size_t completedMoves, bool spindleOn)
{
    livePos_ = p;
    if (completedMoves != liveCompleted_ && completedMoves < liveCompleted_)
        doneCount_ = 0, done_.fill(Qt::transparent);
    liveCompleted_ = completedMoves;
    liveOn_ = spindleOn;
    if (camMode_ == CameraMode::FollowTool || toolZoom_ > 0)
        invalidateLines();
    else
        update();
}

void SimulationView::setToolZoom(double pxPerMm)
{
    toolZoom_ = std::max(0.0, pxPerMm);
    if (toolZoom_ <= 0 && camMode_ == CameraMode::Standard)
        fit();
    invalidateLines();
}

void SimulationView::updateFollow(const cam::Point3 &pos)
{
    if (toolZoom_ > 0 && mode_ == Mode::Plan) {
        scale_ = toolZoom_;
        origin_ = QPointF(width() / 2.0 - pos.x * scale_, height() / 2.0 + pos.y * scale_);
        return;
    }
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
    p.fillRect(rect(), theme::viewportBackground());
    const auto *pr = prog();
    size_t cur = 0;
    cam::Point3 pos{0, 0, 0};
    if (live_) {
        pos = livePos_;
        cur = liveCompleted_;
    } else if (pr && !pr->moves.empty()) {
        pos = pr->positionAt(t_, &cur);
    }
    updateFollow(pos);
    if (!live_)
        advanceMaterial();

    // Detalle fino: se rehace poco después de que la vista deje de cambiar
    if (drag_ == Drag::None && !detailTimer_->isActive()) {
        int face = 0, k = 1;
        QRectF region;
        QPointF focus;
        const bool want = wantedDetail(face, k, region, focus);
        bool stale = want != detail_.valid;
        if (want && detail_.valid) {
            const QRectF in = QRectF(detail_.x0, detail_.y0, detail_.w, detail_.h).intersected(region);
            stale = face != detail_.face || k != detail_.k
                    || (in.width() * in.height() < 0.97 * region.width() * region.height() && region != detail_.wanted);
        }
        if (stale)
            scheduleDetail();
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

    // Capa de calibración (mapa, fiduciales, bordes…)
    auto drawOverlay = [&] {
        if (!overlay_)
            return;
        QPointF a, b;
        double ppm = scale_;
        if (mode_ == Mode::ThreeD && map({pos.x, pos.y, 0}, a) && map({pos.x + 1, pos.y, 0}, b))
            ppm = std::hypot(b.x() - a.x(), b.y() - a.y());
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        overlay_(p, [this](double x, double y, double z, QPointF &out) { return map({x, y, z}, out); }, ppm,
                 mode_ == Mode::ThreeD);
        p.restore();
    };
    if (live_ && (!pr || pr->moves.empty())) {
        drawOverlay();
        if (mode_ == Mode::ThreeD) {
            drawTool3D(p, pos, liveOn_);
            viewcube::paint(p, cam_, viewcube::area());
        } else {
            drawToolPlan(p, pos, liveOn_);
        }
        p.setPen(QColor(210, 210, 210));
        p.drawText(QRectF(8, height() - 22, width() - 16, 18), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("X %1  Y %2  Z %3 mm · sin programa cargado")
                       .arg(pos.x, 0, 'f', 3)
                       .arg(pos.y, 0, 'f', 3)
                       .arg(pos.z, 0, 'f', 3));
        return;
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
    if (!live_ && cur < pr->moves.size() && t_ >= pr->moves[cur].t1)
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

    drawOverlay();

    // Herramienta
    const auto &m = pr->moves[std::min(cur, pr->moves.size() - 1)];
    const bool on = live_ ? liveOn_ : (m.spindleDir != 0 && m.spindle > 0);
    if (mode_ == Mode::ThreeD)
        drawTool3D(p, pos, on);
    else
        drawToolPlan(p, pos, on);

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
    scheduleDetail();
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
        scheduleDetail();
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
    scheduleDetail();
    update();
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
    scheduleDetail();
}

} // namespace adza::app
