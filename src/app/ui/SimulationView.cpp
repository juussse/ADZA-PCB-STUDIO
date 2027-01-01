// SPDX-License-Identifier: MIT
#include "SimulationView.h"

#include <QThread>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>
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
const QColor kResistDark(17, 68, 43);   // la misma capa sobre el sustrato (sin cobre): más oscura, como la real
const QColor kBurn(58, 40, 30);         // material sin cobre (MDF, madera, acrílico…) quemado por el láser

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

/// Datos de la placa que necesita el color de las celdas (copiables a otro hilo).
struct TexStyle {
    float copper = 0.035f;    ///< espesor del cobre (mm)
    bool laser = false;       ///< ya se aplicó la capa protectora (justo antes del primer archivo de láser)
    QColor surface = kFr4, deep = kFr4Deep;   ///< material: arriba y en el fondo de un corte hondo
};

/// Estilo de las texturas: cobre, capa protectora y colores del material.
TexStyle styleFor(const SimBoard &b, bool laser)
{
    TexStyle st;
    st.copper = static_cast<float>(b.copper);
    st.laser = laser;
    if (b.customMaterial) {
        st.surface = b.surface;
        st.deep = b.deep;
    }
    return st;
}

/// Herramienta con la que se hace el movimiento (un G-code externo puede cambiarla dentro del archivo).
const tools::Tool &toolForMove(const SimFile &f, const gcode::Move &m, const tools::Tool &generic)
{
    const tools::Tool *t = f.hasTool ? &f.tool : &generic;
    for (const auto &[line, tool] : f.toolsByLine) {
        if (line > m.line)
            break;
        t = &tool;
    }
    return *t;
}

/// Colorea las celdas [i0,i1]×[j0,j1] del mapa en la imagen (fila 0 = Y máxima).
/// Recorre los datos directamente; con `parallel`, por bandas en varios hilos.
void fillHeightTexture(const sim::HeightMap &m, bool copper, const TexStyle &st, QImage &img, int i0, int j0, int i1,
                       int j1, bool parallel)
{
    const int nx = m.nx(), ny = m.ny();
    const float *z = m.data();
    const uint8_t *ex = m.exposedData();
    const float T = static_cast<float>(m.thickness());
    const float through = -T + 1e-4f;
    const float lim = -st.copper + 1e-4f;
    const float k = 0.12f / static_cast<float>(m.cell());
    const float cu[3] = {float(kCopper.red()), float(kCopper.green()), float(kCopper.blue())};
    const float cuB[3] = {float(kCopperBright.red()), float(kCopperBright.green()), float(kCopperBright.blue())};
    const float rs[3] = {float(kResist.red()), float(kResist.green()), float(kResist.blue())};
    const float rd[3] = {float(kResistDark.red()), float(kResistDark.green()), float(kResistDark.blue())};
    const float bu[3] = {float(kBurn.red()), float(kBurn.green()), float(kBurn.blue())};
    const float fr[3] = {float(st.surface.red()), float(st.surface.green()), float(st.surface.blue())};
    const float fd[3] = {float(st.deep.red() - st.surface.red()), float(st.deep.green() - st.surface.green()),
                         float(st.deep.blue() - st.surface.blue())};
    const bool laser = st.laser;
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
                    const float *c = laser ? ((er && er[i]) ? cuB : rs) : cu;
                    r = c[0], g = c[1], b = c[2];
                    // Borde del cobre junto a un corte: más oscuro, para que las ranuras
                    // finas se distingan también con la placa entera a la vista
                    const bool edge = (i > 0 && zr[i - 1] <= lim) || (i + 1 < nx && zr[i + 1] <= lim)
                                      || (j > 0 && zd[i] <= lim) || (j + 1 < ny && zu[i] <= lim);
                    if (edge)
                        r /= 1.85f, g /= 1.85f, b /= 1.85f;
                } else {
                    const float t = std::clamp(-v / T, 0.0f, 1.0f);
                    if (copper && laser && !(er && er[i]))
                        r = rd[0], g = rd[1], b = rd[2];   // máscara sobre el sustrato (entre pistas)
                    else if (!copper && er && er[i])
                        r = bu[0], g = bu[1], b = bu[2];   // sin cobre: el láser deja la marca quemada
                    else
                        r = fr[0] + fd[0] * t, g = fr[1] + fd[1] * t, b = fr[2] + fd[2] * t;
                }
                // Relieve: luz desde arriba a la izquierda
                const float slope = (zr[il] - zr[ir]) + (zu[i] - zd[i]);
                const float shade = std::clamp(1.0f + slope * k, 0.55f, 1.35f);
                row[i] = qRgb(std::min(255, static_cast<int>(r * shade)), std::min(255, static_cast<int>(g * shade)),
                              std::min(255, static_cast<int>(b * shade)));
            }
        }
    };
    const long long cells = static_cast<long long>(i1 - i0 + 1) * (j1 - j0 + 1);
    const int threads = std::max(1, std::min(QThread::idealThreadCount(), 8));
    if (!parallel || cells < 200000 || threads == 1) {
        rows(j0, j1);
        return;
    }
    QList<QPair<int, int>> bands;
    const int n = j1 - j0 + 1, per = (n + threads - 1) / threads;
    for (int a = j0; a <= j1; a += per)
        bands << qMakePair(a, std::min(j1, a + per - 1));
    QtConcurrent::blockingMap(bands, [&](const QPair<int, int> &bd) { rows(bd.first, bd.second); });
}

// Estilos de las líneas de las trayectorias (se agrupan por estilo para dibujarlas juntas)
constexpr int kStyleRapid = 0, kStyleLaser = 1, kStyleAir = 2, kStyleDepth0 = 3, kDepthLevels = 32;
constexpr int kStyleCount = kStyleDepth0 + kDepthLevels;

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
    liveClock_.start();
    liveTimer_ = new QTimer(this);
    liveTimer_->setInterval(16);
    connect(liveTimer_, &QTimer::timeout, this, [this] {
        if (liveClock_.elapsed() >= liveAnimStart_ + qint64(std::ceil(liveSpanMs_)))
            liveTimer_->stop();   // la última pintada ya es la posición exacta
        update();
    });
    detailWatch_ = new QFutureWatcher<std::shared_ptr<Detail>>(this);
    connect(detailWatch_, &QFutureWatcher<std::shared_ptr<Detail>>::finished, this, &SimulationView::detailFinished);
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
    if (current_ < 0 || current_ >= static_cast<int>(files_.size()))
        return generic_;
    const SimFile &f = files_[static_cast<size_t>(current_)];
    if (!f.toolsByLine.empty() && f.prog && !f.prog->moves.empty()) {
        // La del movimiento en curso
        size_t i = 0;
        f.prog->positionAt(t_, &i);
        return toolForMove(f, f.prog->moves[std::min(i, f.prog->moves.size() - 1)], generic_);
    }
    return f.hasTool ? f.tool : generic_;
}

void SimulationView::setJob(const std::vector<SimFile> &files, int current, const SimBoard &board)
{
    files_ = files;
    current_ = current;
    board_ = board;
    // La capa protectora (máscara) se aplica justo antes del primer archivo de láser,
    // como en la placa real: los archivos anteriores trabajan sobre el cobre desnudo.
    jobUsesLaser_ = false;
    for (int i = 0; i < static_cast<int>(files_.size()) && !jobUsesLaser_; ++i)
        jobUsesLaser_ = files_[static_cast<size_t>(i)].hasTool && files_[static_cast<size_t>(i)].tool.type == tools::ToolType::Laser
                        && i <= current_;
    maxDepth_ = 0.05;
    if (const auto *p = prog())
        maxDepth_ = std::max(maxDepth_, -p->minZ);
    rebuildMoveStyles();
    t_ = 0;
    rebuildBase();
    if (camMode_ == CameraMode::Standard && !userMoved_)
        fit();
    invalidateLines();
}

void SimulationView::setTime(double s)
{
    t_ = s;
    if (!isVisible() || live_ || followsTool()) {
        update();   // oculta: se pone al día al mostrarse; siguiendo a la herramienta cambia toda la vista
        return;
    }
    // Se aplica ya el corte para saber qué zona cambió y repintar solo esa
    QRectF dirty;
    int face = -1;
    advanceMaterial(&dirty, &face);
    updateChanged(dirty, face);
}

void SimulationView::rebuildMoveStyles()
{
    moveStyle_.clear();
    const auto *p = prog();
    if (!p)
        return;
    moveStyle_.reserve(p->moves.size());
    for (const auto &m : p->moves) {
        int st;
        if (m.kind == gcode::MoveKind::Rapid)
            st = kStyleRapid;
        else if (m.spindleDir == 4 && m.spindle > 0)
            st = kStyleLaser;
        else if (std::min(m.from.z, m.to.z) >= -1e-9)
            st = kStyleAir;
        else
            st = kStyleDepth0 + std::clamp(static_cast<int>(-std::min(m.from.z, m.to.z) / maxDepth_ * kDepthLevels), 0,
                                           kDepthLevels - 1);
        moveStyle_.push_back(static_cast<uint8_t>(st));
    }
}

QRegion SimulationView::dynamicRegion(const cam::Point3 &pos) const
{
    // Texto de coordenadas abajo a la izquierda
    QRegion r(QRect(0, height() - 26, std::min(width(), 560), 26));
    const QFontMetrics fm(font());
    const int labelW = fm.horizontalAdvance(toolShortName(tool())) + 24;
    if (mode_ == Mode::Plan) {
        QPointF c;
        map(pos, c);
        const tools::Tool &t = tool();
        const double rs = std::max(t.diameter, 3.175) / 2 * scale_;
        const double R = std::max({rs, std::max(t.diameter, t.tipDiameter) / 2 * scale_, 16.0}) + 4;
        r += QRectF(c.x() - R, c.y() - R, 2 * R, 2 * R).toAlignedRect();
        r += QRect(static_cast<int>(c.x()) + 8, static_cast<int>(c.y()) - 30, labelW, 28);
        return r;
    }
    // 3D: caja de la herramienta proyectada (como en drawTool3D) y su rótulo
    const tools::Tool &t = tool();
    const double shank = std::max(3.175, t.diameter) / 2;
    const double rMax = t.type == tools::ToolType::Laser ? 17.0 : shank + 0.5;
    const double tipZ = mapZ(pos.z);
    const double zTop = t.type == tools::ToolType::Laser ? tipZ + 61 : mapZ(pos.z + 45) + 1;
    QRectF box;
    for (double x : {pos.x - rMax, pos.x + rMax})
        for (double y : {pos.y - rMax, pos.y + rMax})
            for (double z : {tipZ - 1, zTop, mapZ(-board_.thickness)}) {
                QPointF q;
                if (!cam_.project({x, y, z}, width(), height(), q))
                    return QRegion(rect());
                box = box.isNull() ? QRectF(q, QSizeF(0.01, 0.01)) : box.united(QRectF(q, QSizeF(0.01, 0.01)));
            }
    r += box.toAlignedRect().adjusted(-4, -4, 4, 4);
    QPointF a;
    if (cam_.project({pos.x, pos.y, std::max(tipZ, 0.0) + 0.3}, width(), height(), a))
        r += QRect(static_cast<int>(a.x()) + 8, static_cast<int>(a.y()), labelW, 24);
    return r;
}

void SimulationView::updateChanged(const QRectF &dirtyWorld, int dirtyFace)
{
    const auto *pr = prog();
    if (!pr || pr->moves.empty() || linesDirty_ || tex_[currentSide()].isNull()) {
        update();
        return;
    }
    size_t cur = 0;
    const cam::Point3 pos = pr->positionAt(t_, &cur);
    QRegion r = lastDynamic_ + dynamicRegion(pos);
    if (!dirtyWorld.isEmpty()) {
        if (dirtyFace != currentSide()) {
            update();      // la otra cara (taladros que la atraviesan): solo se ve en 3D desde abajo
            return;
        }
        const QPointF corners[4] = {dirtyWorld.topLeft(), dirtyWorld.topRight(), dirtyWorld.bottomLeft(),
                                    dirtyWorld.bottomRight()};
        QRectF box;
        for (const QPointF &c : corners) {
            QPointF q;
            if (!map({c.x(), c.y(), 0}, q)) {
                update();
                return;
            }
            box = box.isNull() ? QRectF(q, QSizeF(0.01, 0.01)) : box.united(QRectF(q, QSizeF(0.01, 0.01)));
        }
        if (mode_ == Mode::ThreeD && cam_.position().z <= 0) {
            update();
            return;
        }
        r += box.toAlignedRect().adjusted(-3, -3, 3, 3);
    }
    // Sin arranque de material, lo recorrido se resalta: los tramos nuevos
    if (!removal_ && showPaths_) {
        size_t completed = cur;
        if (cur < pr->moves.size() && t_ >= pr->moves[cur].t1)
            completed = cur + 1;
        if (completed < doneCount_) {
            update();
            return;
        }
        for (size_t i = doneCount_; i < completed && i < pr->moves.size(); ++i) {
            QPointF a, b;
            if (map(pr->moves[i].from, a) && map(pr->moves[i].to, b))
                r += QRectF(a, b).normalized().toAlignedRect().adjusted(-3, -3, 3, 3);
        }
    }
    update(r);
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

double SimulationView::cameraDistance(double x, double y, double z) const
{
    if (mode_ == Mode::Plan)
        return 0;
    const Vec3 e = cam_.position();
    const double zz = mapZ(z);
    return std::sqrt((e.x - x) * (e.x - x) + (e.y - y) * (e.y - y) + (e.z - zz) * (e.z - zz));
}

void SimulationView::centerOn(double x, double y, double z)
{
    origin_ = QPointF(width() / 2.0 - x * scale_, height() / 2.0 + y * scale_);
    cam_.target = {x, y, z};
    userMoved_ = true;
    invalidateLines();
    scheduleDetail();
    update();
}

bool SimulationView::map(const cam::Point3 &p, QPointF &out) const
{
    if (mode_ == Mode::Plan) {
        out = QPointF(origin_.x() + p.x * scale_, origin_.y() - p.y * scale_);
        return true;
    }
    return cam_.project({p.x, p.y, mapZ(p.z)}, width(), height(), out);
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
        const int s = idx(f.side), o = 1 - s;
        const auto &mv = f.prog->moves;
        for (size_t k = 0; k < std::min(upTo, mv.size()); ++k) {
            const auto &m = mv[k];
            const tools::Tool &t = toolForMove(f, m, generic_);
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
    appliedT_ = -1;
    dropDetail();
    detail_ = Detail{};
    scheduleDetail();
    // Las texturas se rehacen al pintar (y solo la cara que se vea): una vista oculta no gasta nada
    for (int s = 0; s < 2; ++s)
        tex_[s] = QImage();
    update();
}

void SimulationView::advanceMaterial(QRectF *dirtyWorld, int *dirtyFace)
{
    const auto *p = prog();
    if (!p || p->moves.empty() || !removal_ || current_ < 0)
        return;
    const SimFile &f = files_[static_cast<size_t>(current_)];
    const int s = idx(f.side), o = 1 - s;
    if (t_ == appliedT_ && !tex_[s].isNull() && !cur_[s].dirty())
        return;   // ya aplicado (setTime() y después paintEvent())
    appliedT_ = t_;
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
        dropDetail();                // el detalle se rehace con el estado nuevo
        detail_.valid = false;
        detail_.wanted = QRectF();
        scheduleDetail();
    }
    lastCutT_ = t_;
    auto cut = [&](const cam::Point3 &a, const cam::Point3 &b, const gcode::Move &m) {
        const tools::Tool &t = toolForMove(f, m, generic_);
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
    if (dirtyWorld && !tex_[s].isNull() && cur_[s].dirty()) {
        int i0, j0, i1, j1;
        cur_[s].dirtyRect(i0, j0, i1, j1);
        const double c = cur_[s].cell();
        *dirtyWorld = QRectF(QPointF(i0 * c, j0 * c), QPointF((i1 + 1) * c, (j1 + 1) * c));
        if (dirtyFace)
            *dirtyFace = s;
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
        if (hasCopper && jobUsesLaser_ && !m.exposed(i, j)) {
            r = kResistDark.red(), g = kResistDark.green(), b = kResistDark.blue();
        } else if (!hasCopper && m.exposed(i, j)) {
            r = kBurn.red(), g = kBurn.green(), b = kBurn.blue();   // sin cobre: marca quemada del láser
        } else {
            const QColor top = board_.customMaterial ? board_.surface : kFr4;
            const QColor deep = board_.customMaterial ? board_.deep : kFr4Deep;
            r = top.red() + (deep.red() - top.red()) * t;
            g = top.green() + (deep.green() - top.green()) * t;
            b = top.blue() + (deep.blue() - top.blue()) * t;
        }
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
    fillHeightTexture(m, copper, styleFor(board_, jobUsesLaser_), img, i0, j0, i1, j1, true);
}

void SimulationView::updateTexture(int side)
{
    ++texVersion_;   // el relieve 3D se vuelve a dibujar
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
    if (!removal_ || simpleStock_ || !pr || cur_[0].nx() == 0)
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
            dropDetail();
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
    if (detailWatch_->isRunning()) {
        if (detailWanted_ != region)
            detailAgain_ = true;   // al terminar se vuelve a mirar
        return;
    }
    // Con margen alrededor: así no hay que rehacerla a cada paso de la herramienta
    const double Wm = cur_[0].nx() * c, Hm = cur_[0].ny() * c;
    QRectF big = region.adjusted(-region.width() * 0.3, -region.height() * 0.3, region.width() * 0.3, region.height() * 0.3)
                     .intersected(QRectF(0, 0, Wm, Hm));
    big = limitCells(big, focus, dc, maxCells);
    launchDetail(face, k, big.united(region), region);
}

void SimulationView::dropDetail()
{
    ++detailGen_;          // lo que esté calculándose ya no vale
    detailAgain_ = false;
}

void SimulationView::waitForDetail()
{
    detailWatch_->waitForFinished();
    detailFinished();    // sin esperar a la señal (que luego no encontrará nada)
}

void SimulationView::launchDetail(int face, int k, QRectF region, QRectF wanted)
{
    // Todo lo que necesita el cálculo, copiado: el hilo no toca la vista
    struct In {
        std::vector<SimFile> files;
        int current;
        size_t cutUpTo;
        tools::Tool generic, tool;
        int side;
        double cell;
        int nx, ny;
        double thickness;
        board::FlipAxis flip;
        TexStyle style;
        bool copper;
    } in{files_, current_, cutUpTo_, generic_, tool(), currentSide(), cur_[0].cell(), cur_[0].nx(), cur_[0].ny(),
         board_.thickness, board_.flip, styleFor(board_, jobUsesLaser_), faceCopper(face)};
    detailSnapCut_ = cutUpTo_;
    detailLaunchGen_ = detailGen_;
    detailWanted_ = wanted;
    detailAgain_ = false;
    auto job = [in = std::move(in), face, k, region]() -> std::shared_ptr<Detail> {
        auto d = std::make_shared<Detail>();
        const double c = in.cell, dc = c / k;
        // Alineada con las celdas normales
        const double x0 = std::floor(region.left() / c) * c, y0 = std::floor(region.top() / c) * c;
        const double x1 = std::min(in.nx * c, std::ceil(region.right() / c) * c);
        const double y1 = std::min(in.ny * c, std::ceil(region.bottom() / c) * c);
        const int nx = std::max(1, static_cast<int>(std::lround((x1 - x0) / dc)));
        const int ny = std::max(1, static_cast<int>(std::lround((y1 - y0) / dc)));
        d->face = face;
        d->k = k;
        d->x0 = x0;
        d->y0 = y0;
        // Un pelo menos que nx·dc para que reset() no añada una celda por redondeo
        d->map.reset((nx - 1e-6) * dc, (ny - 1e-6) * dc, in.thickness, dc);
        d->mirror.reset((nx - 1e-6) * dc, (ny - 1e-6) * dc, in.thickness, dc);
        d->w = d->map.nx() * dc;
        d->h = d->map.ny() * dc;
        d->valid = true;
        // Se vuelve a simular todo lo hecho hasta ahora, solo en esta zona
        auto skip = [](const tools::Tool &t, const gcode::Move &m) {
            return t.type == tools::ToolType::Laser ? !m.cutting() : std::min(m.from.z, m.to.z) >= 0;
        };
        for (int f = 0; f < in.current && f < static_cast<int>(in.files.size()); ++f) {
            const SimFile &sf = in.files[static_cast<size_t>(f)];
            if (!sf.prog)
                continue;
            for (const auto &m : sf.prog->moves) {
                const tools::Tool &t = toolForMove(sf, m, in.generic);
                if (!skip(t, m))
                    detailCutInto(*d, idx(sf.side), m.from, m.to, t, c, in.nx, in.ny, in.flip);
            }
        }
        if (in.current >= 0 && in.current < static_cast<int>(in.files.size())) {
            const SimFile &sf = in.files[static_cast<size_t>(in.current)];
            if (sf.prog)
                for (size_t i = 0; i < in.cutUpTo && i < sf.prog->moves.size(); ++i) {
                    const auto &m = sf.prog->moves[i];
                    const tools::Tool &t = toolForMove(sf, m, in.generic);
                    if (!skip(t, m))
                        detailCutInto(*d, in.side, m.from, m.to, t, c, in.nx, in.ny, in.flip);
                }
        }
        d->tex = QImage(d->map.nx(), d->map.ny(), QImage::Format_ARGB32_Premultiplied);
        fillHeightTexture(d->map, in.copper, in.style, d->tex, 0, 0, d->map.nx() - 1, d->map.ny() - 1, false);
        d->map.clearDirty();
        return d;
    };
    detailWatch_->setFuture(QtConcurrent::run(std::move(job)));
}

void SimulationView::detailFinished()
{
    if (detailWatch_->future().resultCount() == 0)
        return;
    std::shared_ptr<Detail> d = detailWatch_->result();
    detailWatch_->setFuture(QFuture<std::shared_ptr<Detail>>());   // resultado ya usado
    if (!d || detailLaunchGen_ != detailGen_) {
        scheduleDetail();      // otro estado del material: se pide de nuevo
        return;
    }
    detail_ = std::move(*d);
    detail_.wanted = detailWanted_;
    // Puesta al día: lo que se cortó mientras se calculaba
    if (const auto *p = prog(); p && removal_) {
        const SimFile &f = files_[static_cast<size_t>(current_)];
        const int s = currentSide();
        auto skip = [&](const tools::Tool &t, const gcode::Move &m, const cam::Point3 &a, const cam::Point3 &b) {
            return t.type == tools::ToolType::Laser ? !m.cutting() : std::min(a.z, b.z) >= 0;
        };
        for (size_t i = detailSnapCut_; i < cutUpTo_ && i < p->moves.size(); ++i) {
            const tools::Tool &t = toolForMove(f, p->moves[i], generic_);
            if (!skip(t, p->moves[i], p->moves[i].from, p->moves[i].to))
                detailCut(s, p->moves[i].from, p->moves[i].to, t);
        }
        if (partialCut_ && cutUpTo_ < p->moves.size()) {
            const tools::Tool &t = toolForMove(f, p->moves[cutUpTo_], generic_);
            if (!skip(t, p->moves[cutUpTo_], p->moves[cutUpTo_].from, partialTo_))
                detailCut(s, p->moves[cutUpTo_].from, partialTo_, t);
        }
    }
    if (detail_.map.dirty())
        updateDetailTexture();
    update();
    if (detailAgain_) {
        detailAgain_ = false;
        refreshDetail();
    }
}

void SimulationView::detailCut(int side, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &t)
{
    detailCutInto(detail_, side, a, b, t, cur_[0].cell(), cur_[0].nx(), cur_[0].ny(), board_.flip);
}

void SimulationView::detailCutInto(Detail &d, int side, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &t,
                                   double c, int baseNx, int baseNy, board::FlipAxis flip)
{
    if (side == d.face) {
        d.map.cut({a.x - d.x0, a.y - d.y0, a.z}, {b.x - d.x0, b.y - d.y0, b.z}, t);
        return;
    }
    // Desde la otra cara solo importa lo que la atraviesa (taladros, contorno)
    const bool aroundY = flip == board::FlipAxis::AroundY;
    const double mx0 = aroundY ? baseNx * c - (d.x0 + d.w) : d.x0;
    const double my0 = aroundY ? d.y0 : baseNy * c - (d.y0 + d.h);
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
void SimulationView::setSimpleStock(bool on)
{
    if (simpleStock_ == on)
        return;
    simpleStock_ = on;
    if (on)
        setMaterialRemoval(false);
    update();
}

void SimulationView::drawSimpleStock(QPainter &p)
{
    const double W = board_.width, H = board_.height;
    if (W <= 0 || H <= 0)
        return;
    const QColor base = board_.customMaterial ? board_.surface : kFr4;
    p.setRenderHint(QPainter::Antialiasing, true);
    if (mode_ == Mode::Plan) {
        QPointF a, b;
        map({0, H, 0}, a);
        map({W, 0, 0}, b);
        QColor fill = base;
        fill.setAlpha(70);
        p.setPen(QPen(base.lighter(125), 1.5));
        p.setBrush(fill);
        p.drawRect(QRectF(a, b).normalized());
        return;
    }
    // 3D: caja translúcida; primero las caras de detrás, después las de delante, y las aristas
    const double zb = mapZ(-board_.thickness);
    const Vec3 v[8] = {{0, 0, zb}, {W, 0, zb}, {W, H, zb}, {0, H, zb}, {0, 0, 0}, {W, 0, 0}, {W, H, 0}, {0, H, 0}};
    struct Face {
        int i[4];
        Vec3 n;
    };
    static const Face faces[6] = {{{0, 1, 5, 4}, {0, -1, 0}}, {{1, 2, 6, 5}, {1, 0, 0}}, {{2, 3, 7, 6}, {0, 1, 0}},
                                  {{3, 0, 4, 7}, {-1, 0, 0}}, {{4, 5, 6, 7}, {0, 0, 1}}, {{3, 2, 1, 0}, {0, 0, -1}}};
    const Vec3 cp = cam_.position();
    QPointF pt[8];
    bool ok[8];
    for (int k = 0; k < 8; ++k)
        ok[k] = cam_.project(v[k], width(), height(), pt[k]);
    auto facing = [&](const Face &f) {
        const Vec3 &q = v[f.i[0]];
        return f.n.x * (cp.x - q.x) + f.n.y * (cp.y - q.y) + f.n.z * (cp.z - q.z) > 0;
    };
    const double flatLight = 0.4 + 0.6 * 0.75;
    for (int pass = 0; pass < 2; ++pass)
        for (const auto &f : faces) {
            if (facing(f) != (pass == 1))
                continue;
            if (!ok[f.i[0]] || !ok[f.i[1]] || !ok[f.i[2]] || !ok[f.i[3]])
                continue;
            const double lit = std::clamp((0.4 + 0.6 * std::max(0.0, -0.45 * f.n.x - 0.55 * f.n.y + 0.75 * f.n.z)) / flatLight, 0.5, 1.2);
            QColor c = base;
            c.setRgb(std::min(255, int(c.red() * lit)), std::min(255, int(c.green() * lit)), std::min(255, int(c.blue() * lit)),
                     pass == 1 ? 60 : 35);
            QPolygonF poly;
            for (int k : f.i)
                poly << pt[k];
            p.setPen(Qt::NoPen);
            p.setBrush(c);
            p.drawPolygon(poly);
        }
    // Aristas: las de una cara a la vista, sólidas; las ocultas, tenues
    static const int edges[12][2] = {{0, 1}, {1, 2}, {2, 3}, {3, 0}, {4, 5}, {5, 6}, {6, 7}, {7, 4}, {0, 4}, {1, 5}, {2, 6}, {3, 7}};
    QColor edge = base.lighter(130);
    QColor hidden = edge;
    hidden.setAlpha(70);
    for (const auto &e : edges) {
        if (!ok[e[0]] || !ok[e[1]])
            continue;
        bool visible = false;
        for (const auto &f : faces) {
            int hits = 0;
            for (int k : f.i)
                hits += (k == e[0] || k == e[1]);
            if (hits == 2 && facing(f))
                visible = true;
        }
        p.setPen(visible ? QPen(edge, 1.5) : QPen(hidden, 1, Qt::DashLine));
        p.drawLine(pt[e[0]], pt[e[1]]);
    }
}

void SimulationView::drawBoard(QPainter &p)
{
    if (simpleStock_) {
        drawSimpleStock(p);
        return;
    }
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
    // Imagen sobre un rectángulo del plano z. Si una parte queda detrás de la cámara
    // (muy cerca), se divide en cuatro las veces necesarias; si no, una sola pieza.
    auto texturedRect = [&](double z, const QImage &img, double wx0, double wy0, double wx1, double wy1) {
        if (img.isNull())
            return;
        const QRectF screen(rect());
        std::function<void(double, double, double, double, int)> piece = [&](double fx0, double fy0, double fx1, double fy1,
                                                                           int depth) {
            // Fracciones [fx0,fx1]×[fy0,fy1] del rectángulo (fy = 0 arriba de la imagen = Y máxima)
            const double xa = wx0 + (wx1 - wx0) * fx0, xb = wx0 + (wx1 - wx0) * fx1;
            const double yTop = wy1 - (wy1 - wy0) * fy0, yBot = wy1 - (wy1 - wy0) * fy1;
            QPolygonF dst;
            const bool front = quad({Vec3{xa, yTop, z}, Vec3{xb, yTop, z}, Vec3{xb, yBot, z}, Vec3{xa, yBot, z}}, dst);
            if (!front) {
                if (depth < 5) {
                    const double mx = (fx0 + fx1) / 2, my = (fy0 + fy1) / 2;
                    piece(fx0, fy0, mx, my, depth + 1);
                    piece(mx, fy0, fx1, my, depth + 1);
                    piece(fx0, my, mx, fy1, depth + 1);
                    piece(mx, my, fx1, fy1, depth + 1);
                }
                return;
            }
            if (!dst.boundingRect().intersects(screen))
                return;
            const QRectF src(img.width() * fx0, img.height() * fy0, img.width() * (fx1 - fx0), img.height() * (fy1 - fy0));
            QPolygonF sq;
            sq << QPointF(0, 0) << QPointF(src.width(), 0) << QPointF(src.width(), src.height()) << QPointF(0, src.height());
            QTransform tr;
            if (!QTransform::quadToQuad(sq, dst, tr))
                return;
            p.save();
            p.setRenderHint(QPainter::Antialiasing, false);   // sin costuras entre piezas
            p.setTransform(tr, true);
            // Cada pieza se solapa medio píxel con sus vecinas
            const QRectF srcX = src.adjusted(-0.5, -0.5, 0.5, 0.5).intersected(QRectF(img.rect()));
            p.drawImage(QRectF(srcX.left() - src.left(), srcX.top() - src.top(), srcX.width(), srcX.height()), img, srcX);
            p.restore();
        };
        piece(0, 0, 1, 1, 0);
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
    const QColor sideTop = board_.customMaterial ? board_.surface : kFr4;
    const QColor sideDeep = board_.customMaterial ? board_.deep : kFr4Deep;
    // Con la cámara por encima del fondo de la pieza se dibuja el sólido entero (relieve, paredes
    // de los cortes, mesa en lo atravesado y caras laterales con el perfil del borde); por debajo,
    // la otra cara y las caras laterales lisas.
    const bool solid = cp.z > zb;
    reliefDrawn_ = false;
    auto drawSides = [&](bool fill) {
        p.setRenderHint(QPainter::Antialiasing, true);
        for (const auto &sd : sides) {
            const double d = sd.n.x * (cp.x - sd.p0.x) + sd.n.y * (cp.y - sd.p0.y);
            if (d <= 0)
                continue;
            QPolygonF poly;
            if (!quad(sd.q, poly))
                continue;
            if (fill) {
                p.setPen(QPen(sideDeep.darker(140), 1));
                p.setBrush(sideTop.darker(sd.n.x != 0 ? 112 : 100));
                p.drawPolygon(poly);
            }
            // Cobre: una línea en cada cara que lo tiene (en el espesor real se vería igual de fino)
            p.setPen(QPen(kCopper, fill ? 3 : 2, Qt::SolidLine, Qt::FlatCap));
            if (copperTopFace)
                p.drawLine(poly[0], poly[1]);
            if (copperBotFace)
                p.drawLine(poly[2], poly[3]);
        }
    };
    if (!solid)
        drawSides(true);
    if (solid) {
        // Relieve 3D real de la pieza (paredes y fondos de los cortes a su altura)
        if (tex_[s].isNull() || cur_[s].dirty())
            updateTexture(s);
        // Solo se rasteriza de nuevo si cambió la cámara, el material o el tamaño (al mover
        // la herramienta sin cortar, o al repintar por otra cosa, se reutiliza)
        const ReliefKey key{cam_.yawDeg, cam_.pitchDeg, cam_.distance, cam_.target.x, cam_.target.y, cam_.target.z,
                            cam_.fovDeg, zScale_, width(), height(), s, texVersion_};
        if (!(key == reliefKey_)) {
            ReliefRenderer::Params rp;
            rp.map = &cur_[s];
            rp.colors = &tex_[s];
            rp.zScale = zScale_;
            rp.sideColor = sideTop.darker(108).rgb();
            rp.wallTop = sideTop.rgb();
            rp.wallDeep = sideDeep.rgb();
            relief_.render(rp, cam_, width(), height());
            reliefKey_ = key;
        }
        p.drawImage(QPointF(0, 0), relief_.image());
        reliefDrawn_ = true;
        if (copperTopFace || copperBotFace)
            drawSides(false);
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
    // La pieza tapa la herramienta píxel a píxel. Con el relieve dibujado, su profundidad (con
    // las paredes, la mesa y las caras laterales) es la de partida: la herramienta se ve en los
    // huecos. Si no, la placa es una caja que solo escribe profundidad.
    const double c = cur_[0].nx() > 0 ? cur_[0].cell() : 0;
    const bool relief = reliefDrawn_ && relief_.depth().size() == static_cast<size_t>(width()) * height();
    if (relief)
        r3d_.setInitialDepth(relief_.depth(), width());
    else if (!simpleStock_)   // el prisma simple es translúcido: no tapa la herramienta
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

void SimulationView::drawLines(QPainter &p, size_t from, size_t to, bool done, const QRectF &area) const
{
    const auto *pr = prog();
    if (!pr)
        return;
    p.setRenderHint(QPainter::Antialiasing, true);
    const auto &mv = pr->moves;
    to = std::min(to, mv.size());
    const QRectF view = area.adjusted(-50, -50, 50, 50);
    // Se agrupan por estilo (color, grosor, trazo) y se dibujan de una vez: cambiar de
    // pluma en cada uno de miles de tramos es lo que más costaba
    std::array<QVector<QLineF>, kStyleCount> groups;
    const bool styled = moveStyle_.size() == mv.size();
    const cam::Point3 *prevTo = nullptr;
    QPointF prevB;
    bool prevOk = false;
    for (size_t i = from; i < to; ++i) {
        const auto &m = mv[i];
        if (m.kind == gcode::MoveKind::Rapid && !showRapids_) {
            prevTo = nullptr;
            continue;
        }
        QPointF a, b;
        bool okA;
        // El final de un tramo suele ser el principio del siguiente: se proyecta una vez
        if (prevTo && prevTo->x == m.from.x && prevTo->y == m.from.y && prevTo->z == m.from.z) {
            a = prevB;
            okA = prevOk;
        } else {
            okA = map(m.from, a);
        }
        const bool okB = map(m.to, b);
        prevTo = &m.to;
        prevB = b;
        prevOk = okB;
        if (!okA || !okB)
            continue;
        if (!view.contains(a) && !view.contains(b) && !view.intersects(QRectF(a, b).normalized().adjusted(-1, -1, 1, 1)))
            continue;
        int st;
        if (styled) {
            st = moveStyle_[i];
        } else {
            st = m.kind == gcode::MoveKind::Rapid ? kStyleRapid : kStyleDepth0;
        }
        groups[static_cast<size_t>(st)].append(QLineF(a, b));
    }
    QPen pen;
    pen.setCapStyle(Qt::RoundCap);
    for (int st = 0; st < kStyleCount; ++st) {
        const auto &g = groups[static_cast<size_t>(st)];
        if (g.isEmpty())
            continue;
        QColor c;
        const bool rapid = st == kStyleRapid;
        if (rapid)
            c = done ? QColor(235, 235, 235) : QColor(150, 150, 160);
        else if (st == kStyleLaser)
            c = QColor(120, 255, 90);
        else if (st == kStyleAir)
            c = QColor(255, 220, 90);
        else
            c = mix(QColor(0, 220, 255), QColor(255, 60, 200), (st - kStyleDepth0 + 0.5) / kDepthLevels);
        const int alpha = removal_ ? (rapid ? 55 : 70) : (done ? 255 : 85);
        c.setAlpha(rapid && !removal_ && !done ? 70 : alpha);
        pen.setColor(c);
        pen.setWidthF(rapid ? 0.8 : (done ? 1.6 : 1.1));
        pen.setStyle(rapid ? Qt::DashLine : Qt::SolidLine);
        p.setPen(pen);
        p.drawLines(g);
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
    liveHaveShown_ = false;
    liveTimer_->stop();
    if (on && removal_)
        setMaterialRemoval(false);
    invalidateLines();
}

cam::Point3 SimulationView::liveShown(qint64 now) const
{
    if (!liveHaveShown_)
        return livePos_;
    const double t = std::clamp(double(now - liveAnimStart_) / liveSpanMs_, 0.0, 1.0);
    return {liveFrom_.x + (livePos_.x - liveFrom_.x) * t,
            liveFrom_.y + (livePos_.y - liveFrom_.y) * t,
            liveFrom_.z + (livePos_.z - liveFrom_.z) * t};
}

void SimulationView::setLivePosition(const cam::Point3 &p, size_t completedMoves, bool spindleOn)
{
    const qint64 now = liveClock_.elapsed();
    if (liveHaveShown_) {
        // El ritmo de las respuestas de la máquina marca lo que dura el deslizamiento
        const double gap = double(now - liveLastArrival_);
        liveSpanMs_ = std::clamp(0.5 * liveSpanMs_ + 0.5 * gap, 40.0, 400.0);
    }
    liveLastArrival_ = now;
    const bool jump = std::max({std::abs(p.x - livePos_.x), std::abs(p.y - livePos_.y), std::abs(p.z - livePos_.z)}) > 25.0;
    const bool restart = !liveHaveShown_ || jump || completedMoves < liveCompleted_;
    // Desde donde está dibujada ahora, para no dar un salto al cambiar de destino
    liveFrom_ = restart ? p : liveShown(now);
    livePos_ = p;
    liveAnimStart_ = now;
    liveHaveShown_ = true;
    if (completedMoves != liveCompleted_ && completedMoves < liveCompleted_)
        doneCount_ = 0, done_.fill(Qt::transparent);
    liveCompleted_ = completedMoves;
    liveOn_ = spindleOn;
    if (!restart && !liveTimer_->isActive())
        liveTimer_->start();
    update();   // en planta las trayectorias guardadas se desplazan con la vista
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
    reliefDrawn_ = false;
    const auto *pr = prog();
    size_t cur = 0;
    cam::Point3 pos{0, 0, 0};
    if (live_) {
        pos = liveShown(liveClock_.elapsed());
        cur = liveCompleted_;
    } else if (pr && !pr->moves.empty()) {
        pos = pr->positionAt(t_, &cur);
    }
    updateFollow(pos);
    if (!live_)
        advanceMaterial();
    lastDynamic_ = dynamicRegion(pos);   // lo que habrá que borrar cuando la herramienta se mueva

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
            viewcube::paint(p, cam_, cubeArea());
        } else {
            drawToolPlan(p, pos, liveOn_);
        }
        // Sin texto de posición encima: la posición ya está en CONTROL (como en A1)
        return;
    }
    if (!pr || pr->moves.empty()) {
        p.setPen(QColor(200, 200, 200));
        p.drawText(rect(), Qt::AlignCenter,
                   QStringLiteral("Sin programa.\nGenere las trayectorias y pulse «Simular» en Operaciones,\no abra un archivo de G-code."));
        if (mode_ == Mode::ThreeD)
            viewcube::paint(p, cam_, cubeArea());
        return;
    }
    size_t completed = cur;
    if (!live_ && cur < pr->moves.size() && t_ >= pr->moves[cur].t1)
        completed = cur + 1;

    // Trayectorias
    if (showPaths_) {
        const qreal dpr = devicePixelRatioF();
        const bool plan = mode_ == Mode::Plan;
        if (plan || camMode_ == CameraMode::Standard) {
            QPoint shift;
            QRect area = rect();
            bool valid = !linesDirty_ && !lines_.isNull() && qFuzzyCompare(lines_.devicePixelRatio(), dpr);
            if (plan) {
                // Planta: imagen con un tercio de margen por lado; al desplazar se mueve
                shift = (origin_ - linesOrigin_).toPoint();
                valid = valid && linesScale_ == scale_ && linesArea_.contains(rect().translated(-shift));
                area = rect().adjusted(-width() / 3, -height() / 3, width() / 3, height() / 3);
            } else {
                valid = valid && linesScale_ == 0 && linesArea_ == rect();
            }
            if (!valid) {
                linesArea_ = area;
                linesOrigin_ = origin_;
                linesScale_ = plan ? scale_ : 0;
                shift = QPoint();
                const QSize px = (QSizeF(area.size()) * dpr).toSize();
                lines_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
                lines_.setDevicePixelRatio(dpr);
                lines_.fill(Qt::transparent);
                {
                    QPainter lp(&lines_);
                    lp.translate(-area.topLeft());
                    drawLines(lp, 0, pr->moves.size(), false, area);
                }
                done_ = QImage(px, QImage::Format_ARGB32_Premultiplied);
                done_.setDevicePixelRatio(dpr);
                done_.fill(Qt::transparent);
                doneCount_ = 0;
                linesDirty_ = false;
            }
            p.drawImage(linesArea_.topLeft() + shift, lines_);
            if (!removal_) {
                if (completed < doneCount_) {
                    done_.fill(Qt::transparent);
                    doneCount_ = 0;
                }
                if (completed > doneCount_) {
                    QPainter dp(&done_);
                    dp.translate(-linesArea_.topLeft() - shift);
                    drawLines(dp, doneCount_, completed, true, linesArea_.translated(shift));
                    doneCount_ = completed;
                }
                p.drawImage(linesArea_.topLeft() + shift, done_);
            }
        } else {
            drawLines(p, 0, pr->moves.size(), false, rect());
            if (!removal_)
                drawLines(p, 0, completed, true, rect());
        }
    }

    drawOverlay();

    // Herramienta
    const auto &m = pr->moves[std::min(cur, pr->moves.size() - 1)];
    // Láser: solo se dibuja el haz cuando emite (en los rápidos G0 el modo láser lo apaga)
    const bool on = live_ ? liveOn_
                          : (m.spindleDir != 0 && m.spindle > 0
                             && (tool().type != tools::ToolType::Laser || m.kind != gcode::MoveKind::Rapid));
    if (mode_ == Mode::ThreeD)
        drawTool3D(p, pos, on);
    else
        drawToolPlan(p, pos, on);

    if (mode_ == Mode::ThreeD)
        viewcube::paint(p, cam_, cubeArea());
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
    last_ = e->pos();
    pressAt_ = e->pos();
    // Sobre el cubo: arrastrar gira la cámara; un clic sin mover elige la cara
    cubePress_ = mode_ == Mode::ThreeD && e->button() == Qt::LeftButton && cubeArea().contains(e->position());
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
        update();   // las trayectorias guardadas se desplazan sin volver a dibujarlas
        return;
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

void SimulationView::mouseReleaseEvent(QMouseEvent *e)
{
    if (!cubePress_ && click_ && (e->pos() - pressAt_).manhattanLength() < 4 && click_(e->position(), e->button())) {
        drag_ = Drag::None;
        update();
        return;
    }
    double yaw, pitch;
    if (cubePress_ && (e->pos() - pressAt_).manhattanLength() < 4
        && viewcube::pick(cam_, cubeArea(), QPointF(pressAt_), yaw, pitch)) {
        cam_.yawDeg = yaw;
        cam_.pitchDeg = pitch;
        userMoved_ = true;
        invalidateLines();
    }
    cubePress_ = false;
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
