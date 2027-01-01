// SPDX-License-Identifier: MIT
#include "PcbViewer.h"
#include "Theme.h"

#include "services/ProjectModel.h"

#include <QCoreApplication>
#include <QKeyEvent>
#include <QThread>
#include <QMouseEvent>
#include <QPainter>
#include <QScopeGuard>
#include <QPainterPath>
#include <QRadialGradient>
#include <QVariantAnimation>
#include <QWheelEvent>
#include <QtConcurrent/QtConcurrentMap>
#include <QtConcurrent/QtConcurrentRun>

#include "services/ToolpathGraphics.h"

#include <algorithm>
#include <cmath>

namespace adza::app {

QColor materialColor(board::MaterialType t)
{
    switch (t) {
    case board::MaterialType::Wood: return QColor(196, 150, 96);
    case board::MaterialType::Metal: return QColor(170, 178, 190);
    case board::MaterialType::Plastic: return QColor(120, 176, 210);
    case board::MaterialType::Other: break;
    }
    return QColor(160, 160, 160);
}

namespace {
const QColor kGridMinor(255, 255, 255, 14);
const QColor kGridMajor(255, 255, 255, 34);
const QColor kAxisX(220, 80, 80, 170);
const QColor kAxisY(80, 200, 120, 170);
const QColor kMachine(120, 170, 255);

const QColor kMeasure(255, 220, 90);

QString mm(double v, int dec = 3) { return QString::number(v, 'f', dec); }

/// Escalas de una rejilla fija (2^(k/32), pasos de ~2 %): al acercar y volver a alejar
/// se repiten exactamente las mismas y los mosaicos ya hechos se reutilizan.
double snapScale(double s, bool down = false)
{
    const double k = std::log2(std::max(s, 1e-9)) * 32;
    return std::exp2((down ? std::floor(k) : std::round(k)) / 32);
}

constexpr int kTile = 256;           // lado de un mosaico (píxeles de dispositivo)
constexpr int kMaxTiles = 360;       // ~90 MB como mucho
constexpr int kOverviewPx = 1536;    // lado mayor de la vista general
bool g_animations = true;
} // namespace

PcbViewer::PcbViewer(ProjectModel *model, QWidget *parent)
    : QWidget(parent), model_(model), levelSerial_(std::make_shared<std::atomic<quint64>>(0))
{
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    setAttribute(Qt::WA_OpaquePaintEvent);
    // Hilos propios para los mosaicos (uno libre para la interfaz)
    pool_.setMaxThreadCount(std::max(1, QThread::idealThreadCount() - 1));
    pool_.setExpiryTimeout(5000);
    connect(&geomBuild_, &QFutureWatcher<GeomBuild>::finished, this, &PcbViewer::geometryBuilt);
    connect(&stdRender_, &QFutureWatcher<QImage>::finished, this, &PcbViewer::standardRenderFinished);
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
    connect(model_, &ProjectModel::calibrationChanged, this, [this] { update(); });   // posiciones de los fiduciales
    connect(model_, &ProjectModel::sectionsChanged, this, [this] { update(); });
    connect(model_, &ProjectModel::workModeChanged, this, [this] { fitToContent(); });
    connect(model_, &ProjectModel::materialChanged, this, [this] {
        rebuildStandardPaths();   // lo que sale del material depende de su tamaño
        if (model_->isStandardMode())
            update();
    });
}

PcbViewer::~PcbViewer()
{
    pool_.clear();
    pool_.waitForDone();
    geomBuild_.waitForFinished();
    stdRender_.waitForFinished();
}

void PcbViewer::invalidateScene()
{
    sceneDirty_ = true;
    update();   // se recompone al pintar (una vista oculta no gasta nada)
}

void PcbViewer::viewChanged()
{
    update();
}

void PcbViewer::waitForRender()
{
    for (int guard = 0; guard < 200; ++guard) {
        if (sceneDirty_ && !geomBuild_.isRunning())
            composeScene();
        if (geomBuild_.isRunning()) {
            geomBuild_.waitForFinished();
            QCoreApplication::processEvents();
            continue;
        }
        repaint();
        pool_.waitForDone();
        QCoreApplication::processEvents();
        if (!sceneDirty_ && inFlight_.isEmpty() && !geomBuild_.isRunning()) {
            repaint();
            if (inFlight_.isEmpty())
                return;
        }
    }
}

double PcbViewer::sharpFraction() const
{
    if (!scene_)
        return 0;
    const double dpr = devicePixelRatioF();
    const double s = scale_ * dpr;
    const int mir = side_ == ViewSide::Bottom ? -1 : 1;
    const QPoint off(qRound(origin_.x() * dpr), qRound(origin_.y() * dpr));
    const int W = static_cast<int>(std::ceil(width() * dpr)), H = static_cast<int>(std::ceil(height() * dpr));
    int all = 0, ok = 0;
    for (int ty = static_cast<int>(std::floor(double(-off.y()) / kTile)); ty <= std::floor(double(H - 1 - off.y()) / kTile); ++ty)
        for (int tx = static_cast<int>(std::floor(double(-off.x()) / kTile)); tx <= std::floor(double(W - 1 - off.x()) / kTile); ++tx) {
            ++all;
            auto it = tiles_.find(TileKey{s, mir, tx, ty});
            ok += it != tiles_.end() && it->gen == sceneGen_;
        }
    return all ? double(ok) / all : 1;
}

void PcbViewer::composeScene()
{
    if (geomBuild_.isRunning())
        return;   // al terminar se recompone
    sceneDirty_ = false;
    auto sc = std::make_shared<tiles::Scene>();
    const QTransform placement = model_->placementTransform();
    // Geometría ya calculada de una capa (mismos caminos: comparación inmediata si se comparten)
    auto findLayer = [&](const QPainterPath &f, const QPainterPath &h) -> int {
        for (size_t i = 0; i < layerCache_.size(); ++i)
            if (layerCache_[i].fill == f && layerCache_[i].hair == h)
                return static_cast<int>(i);
        return -1;
    };
    GeomBuild need;
    std::vector<bool> used(layerCache_.size(), false);
    for (int i = 0; i < model_->count(); ++i) {   // también las ocultas: se conservan en caché
        const LayerItem &l = model_->at(i);
        const int c = findLayer(l.source.fill, l.source.hairlines);
        if (c >= 0)
            used[static_cast<size_t>(c)] = true;
    }
    QList<int> order = model_->drawingOrder();
    if (side_ == ViewSide::Bottom)
        std::reverse(order.begin(), order.end());   // desde abajo, la cara inferior queda encima
    for (int i : order) {
        const LayerItem &l = model_->at(i);
        if (!l.visible)
            continue;
        const int c = findLayer(l.source.fill, l.source.hairlines);
        if (c < 0) {
            need.layers.push_back({l.source.fill, l.source.hairlines, nullptr});
            continue;
        }
        tiles::Scene::Layer L;
        L.g = layerCache_[static_cast<size_t>(c)].g;
        L.placement = placement;
        L.color = l.color;
        // Las capas que no se fabrican con la configuración actual se atenúan
        L.opacity = (model_->isFabricated(i) ? l.opacity : l.opacity * 0.18) * layerDim_;
        L.drill = layers::isDrill(l.function);
        sc->layers.push_back(L);
    }
    opCache_.erase(std::remove_if(opCache_.begin(), opCache_.end(), [](const OpCache &c) { return c.src.expired(); }),
                   opCache_.end());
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
            std::shared_ptr<const tiles::OpGeom> g;
            for (const auto &c : opCache_)
                if (c.src.lock() == op.graphics) {
                    g = c.g;
                    break;
                }
            if (!g) {
                need.ops.push_back({op.graphics, nullptr});
                continue;
            }
            tiles::Scene::Op O;
            O.g = g;
            O.selected = i == selectedOp_;
            O.stale = op.status == OpStatus::Stale;
            QColor col = operationColor(op.spec.type);
            col.setAlpha(O.stale ? 70 : (O.selected || selectedOp_ < 0 ? 230 : 110));
            O.color = col;
            O.index = i;
            sc->ops.push_back(O);
        }
    }
    if (!need.layers.empty() || !need.ops.empty()) {
        // Falta geometría: se calcula en otro hilo (las capas a la vez) y se vuelve aquí.
        // Mientras tanto se sigue viendo la escena anterior.
        sceneDirty_ = true;
        geomBuild_.setFuture(QtConcurrent::run([need = std::move(need)]() mutable {
            QtConcurrent::blockingMap(need.layers, [](LayerCache &c) { c.g = tiles::buildLayer(c.fill, c.hair); });
            for (auto &o : need.ops)
                if (auto src = o.src.lock())
                    o.g = tiles::buildOp(*src);
            return std::move(need);
        }));
        return;
    }
    // Capas que ya no existen: fuera de la caché
    for (size_t i = used.size(); i-- > 0;)
        if (!used[i])
            layerCache_.erase(layerCache_.begin() + static_cast<std::ptrdiff_t>(i));
    sc->showToolWidth = showToolWidth_;
    QRectF b;
    for (const auto &l : sc->layers) {
        QRectF lb = l.g->fill.bounds();
        if (!l.g->lines.empty())
            lb = lb.isNull() ? l.g->lines.bounds() : lb.united(l.g->lines.bounds());
        if (lb.isNull())
            continue;
        lb = l.placement.mapRect(lb);
        b = b.isNull() ? lb : b.united(lb);
    }
    for (const auto &o : sc->ops) {
        if (!o.g->bounds.isNull())
            b = b.isNull() ? o.g->bounds : b.united(o.g->bounds);
        sc->maxToolWidth = std::max(sc->maxToolWidth, o.g->toolWidth);
    }
    sc->bounds = b;
    scene_ = sc;
    ++sceneGen_;
    levelSerial_->fetch_add(1);   // lo pendiente de la escena anterior ya no hace falta
    requestOverview();
    update();
}

void PcbViewer::geometryBuilt()
{
    GeomBuild r = geomBuild_.result();
    for (auto &l : r.layers)
        if (l.g)
            layerCache_.push_back(std::move(l));
    for (auto &o : r.ops)
        if (o.g)
            opCache_.push_back(std::move(o));
    sceneDirty_ = true;
    update();
}

void PcbViewer::requestOverview()
{
    if (!scene_ || scene_->bounds.isNull() || overviewBusy_)
        return;
    const double dpr = devicePixelRatioF();
    const int mir = side_ == ViewSide::Bottom ? -1 : 1;
    const QRectF b = scene_->bounds.adjusted(-1, -1, 1, 1);
    const double so = std::min(kOverviewPx / b.width(), kOverviewPx / b.height());
    const QRectF lb = QTransform(mir * so, 0, 0, -so, 0, 0).mapRect(b);
    const QRect dev = lb.toAlignedRect();
    overviewBusy_ = true;
    const quint64 gen = sceneGen_;
    auto sc = scene_;
    QThreadPool *pool = &pool_;
    pool->start(
        [this, sc, so, mir, dev, dpr, gen] {
            QImage img = tiles::renderRegion(*sc, so, mir, dev, dpr);
            QMetaObject::invokeMethod(
                this,
                [this, img, so, mir, dev, gen] {
                    overviewBusy_ = false;
                    if (gen == sceneGen_ && mir == (side_ == ViewSide::Bottom ? -1 : 1)) {
                        overview_ = img;
                        overviewScale_ = so;
                        overviewMirror_ = mir;
                        overviewDev_ = dev;
                        overviewGen_ = gen;
                        update();
                    } else {
                        requestOverview();
                    }
                },
                Qt::QueuedConnection);
        },
        1);   // antes que los mosaicos: es lo que se ve mientras llegan
}

void PcbViewer::requestTiles(const QList<TileKey> &wanted)
{
    if (!scene_)
        return;
    const int maxInFlight = pool_.maxThreadCount() * 2;
    const double dpr = devicePixelRatioF();
    for (const TileKey &k : wanted) {
        if (inFlight_.size() >= maxInFlight)
            break;
        if (inFlight_.contains(k))
            continue;
        // Fuera de todo lo que se dibuja: vacío, sin trabajo
        const QRect dev(k.tx * kTile, k.ty * kTile, kTile, kTile);
        const double m = (scene_->showToolWidth ? scene_->maxToolWidth : 0) + 8 * dpr / k.scale;
        if (!tiles::worldRect(dev, k.scale, k.mirror).intersects(scene_->bounds.adjusted(-m, -m, m, m))) {
            tiles_[k] = Tile{QImage(), sceneGen_, ++useStamp_};
            continue;
        }
        inFlight_.insert(k);
        const quint64 gen = sceneGen_;
        const quint64 serial = levelSerial_->load();
        auto sc = scene_;
        auto serialPtr = levelSerial_;
        pool_.start([this, sc, k, dev, dpr, gen, serial, serialPtr] {
            // Si mientras esperaba cambió la escala o la escena, ya no hace falta
            const bool skip = serialPtr->load() != serial;
            QImage img = skip ? QImage() : tiles::renderRegion(*sc, k.scale, k.mirror, dev, dpr);
            QMetaObject::invokeMethod(
                this, [this, k, gen, img, skip] { tileReady(k, gen, img, skip); }, Qt::QueuedConnection);
        });
    }
}

void PcbViewer::tileReady(const TileKey &k, quint64 gen, const QImage &img, bool skipped)
{
    inFlight_.remove(k);
    if (!skipped) {
        auto it = tiles_.find(k);
        // Uno de una escena anterior solo se guarda si no hay nada mejor (sirve de respaldo)
        if (gen == sceneGen_ || it == tiles_.end() || it->gen < gen)
            tiles_[k] = Tile{img, gen, ++useStamp_};
        evictTiles();
    }
    update();
}

void PcbViewer::evictTiles()
{
    if (tiles_.size() <= kMaxTiles)
        return;
    std::vector<std::pair<quint64, TileKey>> order;
    order.reserve(static_cast<size_t>(tiles_.size()));
    for (auto it = tiles_.cbegin(); it != tiles_.cend(); ++it)
        order.emplace_back(it->used, it.key());
    std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
    const size_t drop = static_cast<size_t>(tiles_.size()) - kMaxTiles * 3 / 4;
    for (size_t i = 0; i < drop && i < order.size(); ++i)
        tiles_.remove(order[i].second);
}

void PcbViewer::paintTiles(QPainter &p)
{
    if (!scene_)
        return;
    const double dpr = devicePixelRatioF();
    const double s = scale_ * dpr;
    const int mir = side_ == ViewSide::Bottom ? -1 : 1;
    if (s != lastLevel_ || mir != lastMirror_) {
        lastLevel_ = s;
        lastMirror_ = mir;
        levelSerial_->fetch_add(1);   // los mosaicos pedidos a otra escala se omiten
        if (overviewMirror_ != mir)
            requestOverview();
    }
    // Posición en el dispositivo del origen del nivel (entera: mosaicos alineados a píxel)
    const QPoint off(qRound(origin_.x() * dpr), qRound(origin_.y() * dpr));
    const int W = static_cast<int>(std::ceil(width() * dpr)), H = static_cast<int>(std::ceil(height() * dpr));
    const int tx0 = static_cast<int>(std::floor(double(-off.x()) / kTile));
    const int tx1 = static_cast<int>(std::floor(double(W - 1 - off.x()) / kTile));
    const int ty0 = static_cast<int>(std::floor(double(-off.y()) / kTile));
    const int ty1 = static_cast<int>(std::floor(double(H - 1 - off.y()) / kTile));
    p.save();
    p.resetTransform();
    p.scale(1 / dpr, 1 / dpr);
    QRegion missing;
    QList<TileKey> want;
    std::vector<std::pair<QPoint, const QImage *>> ready;
    for (int ty = ty0; ty <= ty1; ++ty)
        for (int tx = tx0; tx <= tx1; ++tx) {
            const TileKey k{s, mir, tx, ty};
            const QPoint at(off.x() + tx * kTile, off.y() + ty * kTile);
            auto it = tiles_.find(k);
            if (it != tiles_.end() && it->gen == sceneGen_) {
                it->used = ++useStamp_;
                if (!it->img.isNull())
                    ready.emplace_back(at, &it->img);
                continue;
            }
            missing += QRect(at, QSize(kTile, kTile));
            want << k;
        }
    if (!missing.isEmpty()) {
        // Lo que falta, mientras llega: mosaicos de otras escalas (o de la escena anterior)
        // y, debajo de todo, la vista general. Cada zona se cubre UNA sola vez, con el mejor
        // que haya: las capas son translúcidas y, si se apilaran varias versiones, la vista
        // se vería más opaca un instante (parpadeo al ampliar).
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        const QRect bound = missing.boundingRect();
        std::vector<std::pair<double, std::pair<QRectF, const QImage *>>> backup;
        for (auto it = tiles_.cbegin(); it != tiles_.cend(); ++it) {
            const TileKey &k = it.key();
            if (k.mirror != mir || (k.scale == s && it->gen == sceneGen_))
                continue;
            const double f = s / k.scale;
            if (f > 8 || f < 0.125)
                continue;
            const QRectF r(off.x() + k.tx * kTile * f, off.y() + k.ty * kTile * f, kTile * f, kTile * f);
            if (!r.intersects(bound))
                continue;
            // Mejor = escala más cercana a la actual y de la escena actual
            const double score = std::fabs(std::log(f)) + (it->gen == sceneGen_ ? 0 : 0.01);
            backup.push_back({score, {r, &it->img}});   // imagen nula = zona vacía (también cubre)
        }
        std::sort(backup.begin(), backup.end(), [](const auto &a, const auto &b) { return a.first < b.first; });
        QRegion remaining = missing;
        for (const auto &bk : backup) {
            if (remaining.isEmpty())
                break;
            const QRectF &r = bk.second.first;
            const QRegion here = remaining.intersected(r.toAlignedRect());
            if (here.isEmpty())
                continue;
            if (!bk.second.second->isNull()) {
                p.setClipRegion(here);
                p.drawImage(r, *bk.second.second);
            }
            // Solo los píxeles cubiertos del todo dejan de faltar
            const QRect inner(QPoint(static_cast<int>(std::ceil(r.left())), static_cast<int>(std::ceil(r.top()))),
                              QPoint(static_cast<int>(std::floor(r.right())) - 1, static_cast<int>(std::floor(r.bottom())) - 1));
            remaining -= inner;
        }
        if (!remaining.isEmpty() && !overview_.isNull() && overviewMirror_ == mir) {
            p.setClipRegion(remaining);
            const double f = s / overviewScale_;
            p.drawImage(QRectF(off.x() + overviewDev_.left() * f, off.y() + overviewDev_.top() * f,
                               overviewDev_.width() * f, overviewDev_.height() * f),
                        overview_);
        }
        p.setClipping(false);
    }
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    for (const auto &r : ready)
        p.drawImage(r.first, *r.second);
    p.restore();
    // Primero lo visible (del centro hacia fuera); después un anillo alrededor, para desplazar
    const QPointF c((tx0 + tx1) / 2.0, (ty0 + ty1) / 2.0);
    std::sort(want.begin(), want.end(), [&](const TileKey &a, const TileKey &b) {
        return std::hypot(a.tx - c.x(), a.ty - c.y()) < std::hypot(b.tx - c.x(), b.ty - c.y());
    });
    if (want.isEmpty()) {
        for (int ty = ty0 - 1; ty <= ty1 + 1; ++ty)
            for (int tx = tx0 - 1; tx <= tx1 + 1; ++tx) {
                if (ty >= ty0 && ty <= ty1 && tx >= tx0 && tx <= tx1)
                    continue;
                const TileKey k{s, mir, tx, ty};
                auto it = tiles_.find(k);
                if (it == tiles_.end() || it->gen != sceneGen_)
                    want << k;
                else
                    it->used = ++useStamp_;
            }
    }
    requestTiles(want);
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

void PcbViewer::setAnimationsEnabled(bool on)
{
    g_animations = on;
}

bool PcbViewer::animationsEnabled()
{
    return g_animations;
}

void PcbViewer::setViewSide(ViewSide s)
{
    if (s == side_)
        return;
    // La placa gira sobre el eje vertical que pasa por el centro de la vista
    const bool animate = g_animations && isVisible() && width() > 0 && height() > 0 && everPainted_;
    if (flipAnim_)
        flipAnim_->stop();
    flipT_ = -1;
    if (animate)
        flipFrom_ = grab();
    // Conservar el punto del mundo que está en el centro de la pantalla
    const QPointF c = toWorld(QPointF(width() / 2.0, height() / 2.0));
    side_ = s;
    origin_.setX(width() / 2.0 - mirror() * c.x() * scale_);
    emit viewSideChanged(s);
    invalidateScene();   // cambia el orden de las capas
    if (!animate)
        return;
    flipTo_ = grab();
    if (!flipAnim_) {
        flipAnim_ = new QVariantAnimation(this);
        flipAnim_->setDuration(340);
        flipAnim_->setStartValue(0.0);
        flipAnim_->setEndValue(1.0);
        flipAnim_->setEasingCurve(QEasingCurve::InOutCubic);
        connect(flipAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant &v) {
            flipT_ = v.toDouble();
            update();
        });
        connect(flipAnim_, &QVariantAnimation::finished, this, [this] {
            flipT_ = -1;
            flipFrom_ = flipTo_ = QPixmap();
            update();
        });
    }
    flipT_ = 0;
    flipAnim_->start();
}

void PcbViewer::drawVignette(QPainter &p, const QColor &bg)
{
    // Fondo con viñeta suave hacia los bordes y luz cenital arriba (estilo grafito y cobre).
    // Se compone una sola vez en una imagen opaca del tamaño de la vista en píxeles reales y
    // se copia tal cual en cada fotograma: mezclar una imagen transparente a pantalla completa
    // costaba ~8 ms por fotograma con escalado de Windows al 150 %.
    const qreal dpr = devicePixelRatioF();
    const QSize sz = size() * dpr;
    if (vignette_.size() != sz || vignetteKey_ != bg.rgb()) {
        vignette_ = QImage(sz, QImage::Format_RGB32);
        vignette_.setDevicePixelRatio(dpr);
        vignette_.fill(bg);
        QPainter v(&vignette_);
        const auto done = qScopeGuard([&] { v.end(); vignette_.setDevicePixelRatio(1); });
        const bool dark = bg.lightness() < 128;
        const QRectF r(QPointF(0, 0), QSizeF(size()));
        QRadialGradient g(r.center(), std::hypot(r.width(), r.height()) * 0.62);
        g.setColorAt(0.0, QColor(0, 0, 0, 0));
        g.setColorAt(0.55, QColor(0, 0, 0, 0));
        g.setColorAt(1.0, QColor(0, 0, 0, dark ? 80 : 26));
        v.fillRect(r, g);
        QRadialGradient z(QPointF(r.center().x(), -r.height() * 0.15), r.width() * 0.55);
        z.setColorAt(0.0, QColor(255, 255, 255, dark ? 16 : 40));
        z.setColorAt(1.0, QColor(255, 255, 255, 0));
        v.fillRect(r, z);
        vignetteKey_ = bg.rgb();
    }
    // En píxeles reales (sin escalado): así es una copia directa también al 125 % o 150 %
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Source);
    p.setTransform(QTransform::fromScale(1 / dpr, 1 / dpr));
    p.drawImage(QPoint(0, 0), vignette_);
    p.restore();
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
    if (model_->isStandardMode()) {
        r = QRectF(0, 0, model_->material().width, model_->material().height);
        if (!stdBounds_.isNull())
            r = r.united(stdBounds_);   // también lo que el programa hace fuera del material
    }
    if (r.isNull() || r.width() <= 0 || r.height() <= 0) {
        r = model_->allBounds();
    }
    if ((r.isNull() || r.width() <= 0) && hasMachine_)
        r = QRectF(0, 0, machine_.travelX, machine_.travelY);
    if (r.isNull() || r.width() <= 0 || r.height() <= 0)
        r = QRectF(0, 0, 100, 100);
    const double margin = 0.08;
    // Zona libre: sin lo que tapan las ventanas flotantes (fitInsets_)
    const QRectF free = QRectF(rect()).adjusted(fitInsets_.left(), fitInsets_.top(), -fitInsets_.right(), -fitInsets_.bottom());
    const double fw = std::max(80.0, free.width()), fh = std::max(80.0, free.height());
    const double sx = fw / (r.width() * (1 + 2 * margin));
    const double sy = fh / (r.height() * (1 + 2 * margin));
    scale_ = snapScale(std::clamp(std::min(sx, sy), 0.05, 20000.0), true);
    const QPointF c = r.center();
    const QPointF sc = free.width() >= 80 && free.height() >= 80 ? free.center() : QPointF(width() / 2.0, height() / 2.0);
    origin_ = QPointF(sc.x() - mirror() * c.x() * scale_, sc.y() + c.y() * scale_);
    userView_ = false;
    viewChanged();
}

void PcbViewer::zoomBy(double factor)
{
    // Botones, menú y teclas: el mismo camino rápido que la rueda (imagen escalada al instante y
    // la nítida en otro hilo)
    lastInteraction_.start();
    zoomAt(QPointF(width() / 2.0, height() / 2.0), factor);
}

void PcbViewer::zoomAt(const QPointF &screen, double factor)
{
    const QPointF w = toWorld(screen);
    double ns = snapScale(std::clamp(scale_ * factor, 0.05, 20000.0));
    if (ns == scale_ && factor != 1)   // giro muy pequeño (panel táctil): al menos un paso
        ns = std::clamp(snapScale(scale_ * (factor > 1 ? 1.0219 : 1 / 1.0219)), 0.05, 20000.0);
    scale_ = ns;
    // Mantener el punto bajo el cursor fijo
    origin_ = QPointF(screen.x() - mirror() * w.x() * scale_, screen.y() + w.y() * scale_);
    userView_ = true;
    viewChanged();
}

// ---------------------------------------------------------------------------
void PcbViewer::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    const QColor bg = theme::viewportBackground();
    drawVignette(p, bg);   // fondo + viñeta, opaco
    if (flipT_ >= 0 && !flipFrom_.isNull() && !flipTo_.isNull()) {
        // Giro: la imagen de antes se estrecha hasta el eje y la de después se abre
        const double sx = std::max(0.002, std::fabs(std::cos(3.14159265358979 * flipT_)));
        const QPixmap &img = flipT_ < 0.5 ? flipFrom_ : flipTo_;
        p.save();
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.translate(width() / 2.0, 0);
        p.scale(sx, 1.0);
        p.translate(-width() / 2.0, 0);
        p.drawPixmap(QPointF(0, 0), img);
        p.restore();
        // Sombra en el canto y línea de cobre en el eje cuando la placa está de canto
        p.fillRect(QRectF(width() / 2.0 - width() * sx / 2, 0, width() * sx, height()),
                   QColor(0, 0, 0, static_cast<int>(110 * (1 - sx))));
        QColor edge = theme::accent();
        edge.setAlphaF(0.9 * (1 - sx));
        p.fillRect(QRectF(width() / 2.0 - 1, 0, 2, height()), edge);
        return;
    }
    // Fondos del área de máquina y del material: colores ya mezclados con el fondo
    // (opacos: rellenar es copiar; mezclar con transparencia toda la vista era lo que más costaba)
    {
        auto over = [](const QColor &base, const QColor &top) {
            const double a = top.alphaF();
            return QColor::fromRgbF(base.redF() * (1 - a) + top.redF() * a, base.greenF() * (1 - a) + top.greenF() * a,
                                    base.blueF() * (1 - a) + top.blueF() * a);
        };
        const QColor machineFill(kMachine.red(), kMachine.green(), kMachine.blue(), 10);
        const QColor stockFill(150, 120, 60, 30);
        const auto &b = model_->board();
        const bool standard = model_->isStandardMode();
        QRectF ma;
        if (showMachineArea_ && hasMachine_) {
            const QPointF o = !standard && b.stockDefined ? QPointF(b.stockOrigin.x, b.stockOrigin.y) : QPointF(0, 0);
            ma = worldToScreen().mapRect(QRectF(o.x(), o.y(), machine_.travelX, machine_.travelY));
            p.fillRect(ma, over(bg, machineFill));
        }
        if (standard) {
            const auto &m = model_->material();
            QColor fill = materialColor(m.type);
            fill.setAlpha(105);
            const QRectF st = worldToScreen().mapRect(QRectF(0, 0, m.width, m.height));
            p.fillRect(st, over(bg, fill));
            if (!ma.isNull())
                p.fillRect(st.intersected(ma), over(over(bg, machineFill), fill));
        } else if (b.stockDefined) {
            const QRectF st = worldToScreen().mapRect(QRectF(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight));
            p.fillRect(st, over(bg, stockFill));
            if (!ma.isNull())
                p.fillRect(st.intersected(ma), over(over(bg, machineFill), stockFill));
        }
    }
    // Rejilla y área de máquina: líneas rectas, sin suavizado (mucho más rápido)
    p.setRenderHint(QPainter::Antialiasing, false);
    if (showGrid_)
        drawGrid(p);
    if (showMachineArea_ && hasMachine_)
        drawMachineArea(p);
    p.setRenderHint(QPainter::Antialiasing, true);
    if (model_->isStandardMode()) {
        // Sin capas ni operaciones de PCB: el material base y el programa G-code
        drawWorkMaterial(p);
        if (!stdPrograms_.empty())
            paintStandardPrograms(p);
        drawSections(p);
        // Lengüetas: un cuadrado naranja del largo de la lengüeta
        if (!stdTabs_.empty()) {
            const QTransform t = worldToScreen();
            p.setPen(QPen(QColor(230, 126, 34), 1.5));
            p.setBrush(QColor(230, 126, 34, 90));
            for (const auto &c : stdTabs_) {
                const QRectF r = t.mapRect(QRectF(c.x - stdTabSize_ / 2, c.y - stdTabSize_ / 2, stdTabSize_, stdTabSize_));
                p.drawRect(r.width() < 6 ? QRectF(r.center() - QPointF(3, 3), QSizeF(6, 6)) : r);
            }
        }
        drawProgramDrag(p);
        drawHighlight(p);
        drawMeasurement(p);
        everPainted_ = true;
        return;
    }
    drawStock(p);
    // Capas y trayectorias: mosaicos (ver ViewerTiles.h)
    if (sceneDirty_)
        composeScene();
    if (!scene_ && geomBuild_.isRunning() && !everPainted_) {
        // La primera vez se espera: así una captura recién abierta ya muestra la placa
        geomBuild_.waitForFinished();
        geometryBuilt();
        composeScene();
    }
    paintTiles(p);
    everPainted_ = true;
    // Posiciones de los fiduciales (se editan en la operación «Agujeros fiduciales»):
    // visibles aunque la operación aún no esté generada
    if (showOps_) {
        const auto &ops = model_->operations();
        bool show = false;
        for (int i = 0; i < ops.size(); ++i)
            if (ops[i].spec.type == cam::OperationType::Fiducials && (!onlySelected_ || i == selectedOp_))
                show = show || ops[i].spec.enabled || i == selectedOp_;
        const auto &f = model_->calibration().fiducials;
        if (show && !f.positions.empty()) {
            const QTransform t = worldToScreen();
            const QColor c = operationColor(cam::OperationType::Fiducials);
            for (size_t i = 0; i < f.positions.size(); ++i) {
                const QPointF sp = t.map(QPointF(f.positions[i].x, f.positions[i].y));
                const double r = std::max(4.0, f.diameter / 2 * scale_);
                p.setPen(QPen(c, 1.4, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawEllipse(sp, r, r);
                p.drawLine(sp + QPointF(-r * 0.5, 0), sp + QPointF(r * 0.5, 0));
                p.drawLine(sp + QPointF(0, -r * 0.5), sp + QPointF(0, r * 0.5));
                p.setPen(c);
                p.drawText(sp + QPointF(r + 3, -r - 2), QString::number(i + 1));
            }
        }
    }
    // Punto de inicio de la operación seleccionada
    if (scene_) {
        for (const auto &o : scene_->ops) {
            if (!o.selected || !o.g->hasFirstPoint)
                continue;
            const QPointF sp = worldToScreen().map(o.g->firstPoint);
            p.setPen(QPen(o.color, 1));
            p.setBrush(o.color);
            p.drawEllipse(sp, 4, 4);   // punto de inicio, sin rótulo encima de la vista
            p.setBrush(Qt::NoBrush);
        }
    }
    drawHighlight(p);
    drawMeasurement(p);
    drawOverlay(p);
}

void PcbViewer::drawHighlight(QPainter &p)
{
    if (highlight_.isEmpty())
        return;
    QColor fill = theme::accent();
    fill.setAlpha(28);
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    if (highlightLayer_ >= 0 && highlightLayer_ < model_->count() && !model_->isStandardMode()) {
        // Capa: se ilumina su propia geometría (pistas, pads, contorno…) en el color de acento,
        // para ver exactamente qué es y no solo la caja que la rodea
        const LayerItem &l = model_->at(highlightLayer_);
        p.setTransform(model_->placementTransform() * worldToScreen());
        QColor glow = theme::accent();
        glow.setAlpha(150);
        QPen pen(theme::accent(), 2);
        pen.setCosmetic(true);
        p.setPen(pen);
        p.setBrush(glow);
        p.drawPath(l.source.fill);
        p.setBrush(Qt::NoBrush);
        p.drawPath(l.source.hairlines);
        p.restore();
        return;
    }
    p.setPen(QPen(theme::accent(), 2, Qt::DashLine));
    p.setBrush(fill);
    for (const QRectF &r : highlight_)
        p.drawRoundedRect(worldToScreen().mapRect(r).adjusted(-4, -4, 4, 4), 4, 4);
    p.restore();
}

QRectF PcbViewer::programBounds(int i) const
{
    if (i < 0 || i >= static_cast<int>(stdPrograms_.size()) || !stdPrograms_[static_cast<size_t>(i)])
        return {};
    const auto &p = *stdPrograms_[static_cast<size_t>(i)];
    return p.hasBounds ? QRectF(QPointF(p.minX, p.minY), QPointF(p.maxX, p.maxY)) : QRectF();
}

void PcbViewer::setHighlight(const QList<QRectF> &worldRects, int layer)
{
    if (highlight_ == worldRects && highlightLayer_ == layer)
        return;
    highlight_ = worldRects;
    highlightLayer_ = worldRects.isEmpty() ? -1 : layer;
    update();
}

bool PcbViewer::cancelAction()
{
    if (placing_ >= 0) {
        setPlacingFiducials(false);
        emit placingFinished();
        return true;
    }
    if (measure_ != MeasureState::Idle) {
        measure_ = MeasureState::Idle;
        emit measurementChanged({});
        update();
        return true;
    }
    return false;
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
            if (s * scale_ >= 14) {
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

    // Fondo punteado: un punto en cada cruce de la rejilla menor y uno mayor en la mayor
    // (rectángulos de 1-2 px: rellenar es mucho más rápido que trazar)
    const bool dark = theme::viewportBackground().lightness() < 128;
    const QColor dotMinor = dark ? QColor(255, 255, 255, 78) : QColor(0, 0, 0, 60);
    const QColor dotMajor = dark ? QColor(255, 255, 255, 120) : QColor(0, 0, 0, 100);
    std::vector<int> xs, ys;
    std::vector<char> xMaj, yMaj;
    for (double x = x0; x <= x1; x += step) {
        xs.push_back(static_cast<int>(std::round(t.map(QPointF(x, 0)).x())));
        xMaj.push_back(std::fabs(std::remainder(x, major)) < step * 0.01);
    }
    for (double y = y0; y <= y1; y += step) {
        ys.push_back(static_cast<int>(std::round(t.map(QPointF(0, y)).y())));
        yMaj.push_back(std::fabs(std::remainder(y, major)) < step * 0.01);
    }
    // Los puntos se desvanecen al alejarse de la pieza (centro de lo visible del diseño, o
    // de la vista si no hay nada)
    QPointF focus(width() / 2.0, height() / 2.0);
    double reach = 0.62 * std::max(width(), height());
    const QRectF vb = model_->isStandardMode() ? QRectF() : model_->visibleBounds();
    if (!vb.isNull() && vb.width() > 0) {
        const QRectF sb = t.mapRect(vb);
        focus = sb.center();
        reach = std::max(reach * 0.75, 0.5 * std::hypot(sb.width(), sb.height()) + 0.35 * std::max(width(), height()));
    }
    for (size_t j = 0; j < ys.size(); ++j)
        for (size_t i = 0; i < xs.size(); ++i) {
            const double d = std::hypot(xs[i] - focus.x(), ys[j] - focus.y()) / reach;
            const double f = std::clamp(1.15 - d, 0.0, 1.0);
            if (f <= 0.02)
                continue;
            QColor c = xMaj[i] && yMaj[j] ? dotMajor : dotMinor;
            c.setAlphaF(c.alphaF() * f);
            if (xMaj[i] && yMaj[j])
                p.fillRect(QRect(xs[i] - 1, ys[j] - 1, 2, 2), c);
            else
                p.fillRect(QRect(xs[i], ys[j], 1, 1), c);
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

    gridStep_ = step;   // la escala de la rejilla va en la ayuda del visor, no escrita encima

}

void PcbViewer::drawMachineArea(QPainter &p)
{
    // Referencia: si hay material definido, el área útil se dibuja desde el
    // origen de trabajo (suponiendo que coincide con el origen de la máquina).
    const auto &b = model_->board();
    const bool fromWork = b.stockDefined || model_->isStandardMode();
    const QPointF o = b.stockDefined && !model_->isStandardMode() ? QPointF(b.stockOrigin.x, b.stockOrigin.y) : QPointF(0, 0);
    const QRectF area(o.x(), o.y(), machine_.travelX, machine_.travelY);
    const QRectF s = worldToScreen().mapRect(area);
    QPen pen(kMachine, 1.2, Qt::DashLine);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);   // el fondo ya se pintó (paintEvent)
    p.drawRect(s);
    p.setBrush(Qt::NoBrush);
    p.setPen(kMachine);
    p.drawText(s.topLeft() + QPointF(6, -6),
               QStringLiteral("Área útil %1 × %2 mm (%3) — %4")
                   .arg(machine_.travelX)
                   .arg(machine_.travelY)
                   .arg(QString::fromStdString(machine_.name),
                        fromWork ? QStringLiteral("desde el origen de trabajo")
                                 : QStringLiteral("desde el origen de los archivos")));
}

void PcbViewer::setStandardTabs(std::vector<geo::Point> tabs, double size)
{
    stdTabs_ = std::move(tabs);
    stdTabSize_ = size;
    update();
}

void PcbViewer::setStandardPrograms(std::vector<std::shared_ptr<const gcode::Program>> programs)
{
    const bool first = stdPrograms_.empty() && !programs.empty();
    stdPrograms_ = std::move(programs);
    rebuildStandardPaths();
    if (first && model_->isStandardMode())
        fitToContent();
    update();
}

namespace {
constexpr double kStdLodTol[] = {0.0, 0.02, 0.08, 0.3, 1.2};   // mm
}

void PcbViewer::setStandardMoveStates(std::vector<std::vector<char>> states)
{
    if (states == stdMoveStates_)
        return;
    stdMoveStates_ = std::move(states);
    rebuildStandardPaths();
    update();
}

void PcbViewer::setSelectedSection(int index)
{
    selectedSection_ = index;
    update();
}

void PcbViewer::setPlacingFiducials(bool on)
{
    placing_ = on ? 0 : -1;
    setCursor(on ? Qt::CrossCursor : (tool_ == Tool::Measure ? Qt::CrossCursor : Qt::ArrowCursor));
    update();
}

const calib::SectionPlan &PcbViewer::shownPlan() const
{
    return dragSection_ >= 0 || dragFiducial_ >= 0 ? dragPlan_ : model_->sectionPlan();
}

int PcbViewer::fiducialAt(const QPointF &screen) const
{
    const auto &plan = shownPlan();
    const QTransform t = worldToScreen();
    const double r = std::max(6.0, plan.fiducialDiameter / 2 * scale_) + 3;
    for (size_t i = 0; i < plan.fiducials.size(); ++i)
        if (QLineF(t.map(QPointF(plan.fiducials[i].x, plan.fiducials[i].y)), screen).length() <= r)
            return static_cast<int>(i);
    return -1;
}

int PcbViewer::sectionAt(const QPointF &screen) const
{
    const auto &plan = shownPlan();
    const QPointF w = toWorld(screen);
    auto inside = [&](int k) {
        const auto &s = plan.sections[static_cast<size_t>(k)];
        return w.x() >= s.x0 && w.x() <= s.x0 + s.w && w.y() >= s.y0 && w.y() <= s.y0 + s.h;
    };
    if (selectedSection_ >= 0 && selectedSection_ < static_cast<int>(plan.sections.size()) && inside(selectedSection_))
        return selectedSection_;   // la elegida primero (las secciones se solapan)
    for (int k = static_cast<int>(plan.sections.size()) - 1; k >= 0; --k)
        if (inside(k))
            return k;
    return -1;
}

void PcbViewer::drawSections(QPainter &p)
{
    const auto &plan = shownPlan();
    if (!plan.enabled)
        return;
    const QTransform t = worldToScreen();
    for (size_t k = 0; k < plan.sections.size(); ++k) {
        const auto &s = plan.sections[k];
        const bool sel = static_cast<int>(k) == selectedSection_;
        const QRectF r = t.mapRect(QRectF(s.x0, s.y0, s.w, s.h));
        QColor c = s.cut ? QColor(150, 150, 150) : sel ? QColor(150, 240, 110) : QColor(255, 220, 110);
        p.setPen(QPen(c, sel ? 2.2 : 1.3, sel ? Qt::SolidLine : Qt::DashLine));
        QColor fill = c;
        fill.setAlpha(sel ? 28 : 10);
        p.setBrush(fill);
        p.drawRect(r);
        p.setPen(c);
        p.drawText(r.adjusted(6, 4, -6, -4), Qt::AlignLeft | Qt::AlignTop,
                   QStringLiteral("Sección %1%2").arg(k + 1).arg(s.cut ? QStringLiteral(" (cortada)") : QString()));
    }
    for (size_t i = 0; i < plan.fiducials.size(); ++i) {
        const QPointF c = t.map(QPointF(plan.fiducials[i].x, plan.fiducials[i].y));
        const double r = std::max(4.0, plan.fiducialDiameter / 2 * scale_);
        const QColor col(255, 120, 200);
        p.setPen(QPen(col, 1.8));
        p.setBrush(QColor(255, 120, 200, 50));
        p.drawEllipse(c, r, r);
        p.drawLine(c + QPointF(-r - 4, 0), c + QPointF(r + 4, 0));
        p.drawLine(c + QPointF(0, -r - 4), c + QPointF(0, r + 4));
        p.drawText(c + QPointF(r + 5, -r - 3), QStringLiteral("F%1").arg(i + 1));
    }
    if (placing_ >= 0) {
        p.setPen(QColor(255, 120, 200));
        p.drawText(QRectF(8, 28, width() - 16, 20), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("Clic para colocar el fiducial %1 de 3 (Esc: terminar)").arg(placing_ + 1));
    }
}

int PcbViewer::standardLod(double scale, double maxErrorPx)
{
    const double tolWorld = maxErrorPx / std::max(1e-9, scale);
    int lod = 0;
    for (int k = 0; k < kStdLods; ++k)
        if (kStdLodTol[k] <= tolWorld)
            lod = k;
    return lod;
}

bool PcbViewer::drawStandardPaths(QPainter &p, const StdPaths &paths, int lod, const QRectF &visibleWorld, bool fast,
                                  const std::atomic<quint64> *cancel, quint64 serial)
{
    // Con `fast` (la franja que se dibuja al instante): líneas de 1 px sin discontinuas, el
    // camino más rápido del pintor
    QPen rapid(QColor(150, 162, 184, 150), fast ? 0.0 : 1.0, fast ? Qt::SolidLine : Qt::DashLine);
    QPen feed(QColor(70, 200, 255), fast ? 0.0 : 1.3);
    QPen out(QColor(240, 72, 72), fast ? 0.0 : 2.2);
    // Corte por secciones: hecho (gris), sin sección (violeta), de la sección elegida (verde
    // claro) y apartado por un fiducial (naranja)
    QPen done(QColor(135, 135, 135, 200), fast ? 0.0 : 1.2);
    QPen none(QColor(200, 70, 230), fast ? 0.0 : 2.0);
    QPen chosen(QColor(150, 240, 110), fast ? 0.0 : 1.6);
    QPen hazard(QColor(255, 150, 40), fast ? 0.0 : 2.0);
    const QPen pens[kStdKinds] = {rapid, feed, out, done, none, chosen, hazard};
    int n = 0;
    for (int kind = 0; kind < kStdKinds; ++kind) {
        QPen pen = pens[kind];
        pen.setCosmetic(true);
        p.setPen(pen);
        for (const auto &poly : paths.lines[kind][lod]) {
            // Un dibujo que ya no hace falta se deja a medias (se mira cada pocas polilíneas)
            if (cancel && (++n & 31) == 0 && cancel->load(std::memory_order_relaxed) != serial)
                return false;
            // (a mano: QRectF::intersects descarta las cajas sin área, la de un tramo recto
            // horizontal o vertical, y esos tramos no se dibujaban)
            const QRectF b = poly.boundingRect();
            if (b.left() <= visibleWorld.right() && b.right() >= visibleWorld.left() && b.top() <= visibleWorld.bottom()
                && b.bottom() >= visibleWorld.top())
                p.drawPolyline(poly);
        }
    }
    return true;
}

QImage PcbViewer::renderStandardImage(const StdPaths &paths, const QTransform &xf, QSize size, qreal dpr, double scale,
                                      const QRectF &clip, const std::atomic<quint64> *cancel, quint64 serial)
{
    QImage img(size * dpr, QImage::Format_ARGB32_Premultiplied);
    img.setDevicePixelRatio(dpr);
    img.fill(Qt::transparent);
    // Nivel de detalle: el más simple cuyo error queda por debajo de medio píxel
    const int lod = standardLod(scale, 0.5);
    QPainter p(&img);
    // Suavizado solo si hay pocos puntos: con decenas de miles es lo que más cuesta
    p.setRenderHint(QPainter::Antialiasing, paths.points[lod] < 20000);
    const QRectF area = clip.isNull() ? QRectF(QPointF(0, 0), QSizeF(size)) : clip;
    if (!clip.isNull())
        p.setClipRect(clip);
    p.setWorldTransform(xf);
    const QRectF visible = xf.inverted().mapRect(area).adjusted(-1, -1, 1, 1);
    if (!drawStandardPaths(p, paths, lod, visible, false, cancel, serial))
        return QImage();
    return img;
}

QSize PcbViewer::standardCacheSize() const
{
    return QSize(width() + 2 * qRound(width() * kStdMargin), height() + 2 * qRound(height() * kStdMargin));
}

QTransform PcbViewer::standardCacheTransform() const
{
    // Desplazamiento entero: la imagen queda alineada a píxel con la vista
    return worldToScreen() * QTransform::fromTranslate(qRound(width() * kStdMargin), qRound(height() * kStdMargin));
}

void PcbViewer::renderStandardCache()
{
    // En el acto solo la parte visible (cuesta lo mismo que sin margen); el margen, en otro hilo
    QElapsedTimer t;
    t.start();
    stdCacheXf_ = standardCacheTransform();
    stdCacheDirty_ = false;
    ++stdSyncRenders_;
    stdCacheValid_ = QRectF(QPointF(qRound(width() * kStdMargin), qRound(height() * kStdMargin)), QSizeF(size()));
    stdCache_ = stdPaths_ ? renderStandardImage(*stdPaths_, stdCacheXf_, standardCacheSize(), devicePixelRatioF(), scale_,
                                                stdCacheValid_)
                          : QImage();
    if (stdCache_.isNull())
        stdCacheValid_ = QRectF();
    stdStats_.lastSyncMs = t.nsecsElapsed() / 1e6;
}

void PcbViewer::requestStandardRender()
{
    if (!stdPaths_)
        return;
    const QTransform target = standardCacheTransform();
    if (stdRender_.isRunning()) {
        // El que está en marcha sirve si es de esta escala y la vista cabe en su zona con algo de
        // margen todavía: se deja terminar (si no, mientras se arrastra no acabaría ninguno)
        const QRectF viewInImg = (worldToScreen().inverted() * stdRenderXf_).mapRect(QRectF(rect()));
        const double mx = width() * kStdMargin * 0.25, my = height() * kStdMargin * 0.25;
        const bool sameScale = stdRenderXf_.m11() == target.m11() && stdRenderXf_.m22() == target.m22();
        const QRectF imgRect(QPointF(0, 0), QSizeF(standardCacheSize()));
        if (sameScale && stdRenderSerial_ == stdSerial_ && imgRect.adjusted(mx, my, -mx, -my).contains(viewInImg))
            return;
        ++stdStats_.canceled;
    }
    const quint64 serial = ++stdRequest_;
    stdCancel_->store(serial);   // el que estuviera en marcha lo ve y se deja a medias
    stdRenderXf_ = target;
    stdRenderSerial_ = stdSerial_;
    stdRender_.setFuture(QtConcurrent::run([paths = stdPaths_, xf = target, sz = standardCacheSize(), dpr = devicePixelRatioF(),
                                            scale = scale_, cancel = stdCancel_, serial] {
        QElapsedTimer t;
        t.start();
        QImage img = renderStandardImage(*paths, xf, sz, dpr, scale, QRectF(), cancel.get(), serial);
        if (!img.isNull())
            img.setText(QStringLiteral("ms"), QString::number(t.nsecsElapsed() / 1e6));
        return img;
    }));
}

void PcbViewer::standardRenderFinished()
{
    QImage img = stdRender_.result();
    // Solo vale si no se canceló y las trayectorias y el tamaño siguen siendo los mismos
    if (!img.isNull() && stdRenderSerial_ == stdSerial_ && !stdCacheDirty_ && stdCancel_->load() == stdRequest_ &&
        img.size() == standardCacheSize() * devicePixelRatioF()) {
        stdCache_ = std::move(img);
        stdCacheXf_ = stdRenderXf_;
        stdCacheValid_ = QRectF(QPointF(0, 0), QSizeF(standardCacheSize()));
        stdStats_.lastBackgroundMs = stdCache_.text(QStringLiteral("ms")).toDouble();
        ++stdAsyncRenders_;
    }
    update();   // al pintar se pide otro si la vista ya está en otra parte
}

void PcbViewer::paintStandardPrograms(QPainter &p)
{
    // Imagen en caché: solo se vuelve a dibujar al cambiar la vista o el programa (mover el
    // ratón, medir o las notificaciones repintan sin coste). Cubre la vista y un margen del 50 %
    // a cada lado: al arrastrar, lo que entra ya está dibujado.
    const qreal dpr = devicePixelRatioF();
    const QTransform xf = worldToScreen();
    const QTransform target = standardCacheTransform();
    const QRectF imgRect(QPointF(0, 0), QSizeF(standardCacheSize()));
    const bool interacting = lastInteraction_.isValid() && lastInteraction_.elapsed() < 300;
    const bool sizeOk = !stdCache_.isNull() && stdCache_.size() == standardCacheSize() * dpr;
    auto sameScale = [](const QTransform &a, const QTransform &b) { return a.m11() == b.m11() && a.m22() == b.m22(); };
    const bool renderingThis = stdRender_.isRunning() && stdRenderSerial_ == stdSerial_ && sameScale(stdRenderXf_, target);
    if (stdCacheDirty_ || !sizeOk || (!sameScale(stdCacheXf_, target) && !interacting && !renderingThis))
        renderStandardCache();
    if (stdCache_.isNull())
        return;
    // De la imagen en caché a la pantalla (traslación pura si no cambió la escala)
    const QTransform toScreen = stdCacheXf_.inverted() * xf;
    const QRect view = rect();
    const QRectF coveredF = toScreen.mapRect(stdCacheValid_).intersected(QRectF(view));
    // Solo cuentan los píxeles cubiertos del todo
    const QRect covered(QPoint(static_cast<int>(std::ceil(coveredF.left() - 1e-6)), static_cast<int>(std::ceil(coveredF.top() - 1e-6))),
                        QPoint(static_cast<int>(std::floor(coveredF.right() + 1e-6)) - 1,
                               static_cast<int>(std::floor(coveredF.bottom() + 1e-6)) - 1));
    p.save();
    p.setRenderHint(QPainter::SmoothPixmapTransform, false);
    p.setTransform(toScreen, true);
    p.drawImage(QPointF(0, 0), stdCache_);
    p.restore();
    const QRegion missing = QRegion(view).subtracted(covered.isValid() && !coveredF.isEmpty() ? QRegion(covered) : QRegion());
    const double viewArea = double(view.width()) * view.height();
    stdStats_.cachedFraction = viewArea > 0 && covered.isValid() ? double(covered.width()) * covered.height() / viewArea : 0;
    stdStats_.uncovered = 0;
    if (!missing.isEmpty() && stdPaths_) {
        // La vista salió de la imagen en caché (arrastre largo o zoom hacia fuera): la franja que
        // entra se dibuja ahora con poco detalle (error ≤ 3 px, sin suavizado) y la nítida llega
        // del otro hilo. Así nunca se ve una zona vacía.
        QElapsedTimer t;
        t.start();
        const int lod = standardLod(scale_, 3.0);
        p.save();
        p.setRenderHint(QPainter::Antialiasing, false);
        for (const QRect &r : missing) {
            p.setClipRect(r);
            p.setWorldTransform(xf);
            drawStandardPaths(p, *stdPaths_, lod, xf.inverted().mapRect(QRectF(r)).adjusted(-1, -1, 1, 1), true);
            p.resetTransform();
        }
        p.restore();
        stdStats_.lastStripMs = t.nsecsElapsed() / 1e6;
        stdStats_.maxStripMs = std::max(stdStats_.maxStripMs, stdStats_.lastStripMs);
        ++stdStats_.strips;
    } else if (!missing.isEmpty()) {
        stdStats_.uncovered = 1 - stdStats_.cachedFraction;
    }
    // ¿Hace falta una imagen nueva? Otra escala, la imagen sin terminar, algo sin cubrir, poco
    // margen por algún lado (se adelanta al arrastre) o desplazada una fracción de píxel
    const QRectF viewInCache = (xf.inverted() * stdCacheXf_).mapRect(QRectF(view));
    const double mx = width() * kStdMargin * 0.5, my = height() * kStdMargin * 0.5;
    const bool lowMargin = !imgRect.adjusted(mx, my, -mx, -my).contains(viewInCache);
    auto frac = [dpr](double v) { return std::fabs(v * dpr - std::round(v * dpr)) > 1e-6; };
    const bool fractional = frac(toScreen.dx()) || frac(toScreen.dy());
    if (!sameScale(stdCacheXf_, target) || stdCacheValid_ != imgRect || !missing.isEmpty() || lowMargin || fractional)
        requestStandardRender();
}

void PcbViewer::rebuildStandardPaths()
{
    auto paths = std::make_shared<StdPaths>();
    ++stdSerial_;
    stdCacheDirty_ = true;
    stdBounds_ = QRectF();
    const auto &m = model_->material();
    const double eps = 1e-3;
    auto outXY = [&](const cam::Point3 &q) {
        return q.x < -eps || q.y < -eps || q.x > m.width + eps || q.y > m.height + eps;
    };
    // Polilíneas por tipo de tramo (0 rápido, 1 avance, 2 fuera del material): se encadenan
    // mientras el recorrido es continuo y del mismo tipo; cada una, partida en trozos pequeños
    // (≤ kStdChunkMm de lado, ≤ 512 puntos) para descartar deprisa lo que queda fuera de la zona
    // que se dibuja: una franja de la vista solo dibuja los trozos que la tocan
    constexpr double kStdChunkMm = 6.0;
    std::vector<QPolygonF> full[kStdKinds];
    QRectF chunkBox[kStdKinds];
    int lastKind = -1;
    QPointF lastEnd;
    for (size_t pi = 0; pi < stdPrograms_.size(); ++pi) {
        const auto &prog = stdPrograms_[pi];
        if (!prog)
            continue;
        const std::vector<char> *states = pi < stdMoveStates_.size() && stdMoveStates_[pi].size() == prog->moves.size()
                                              ? &stdMoveStates_[pi]
                                              : nullptr;
        for (size_t mi = 0; mi < prog->moves.size(); ++mi) {
            const auto &mv = prog->moves[mi];
            const bool inside = std::min(mv.from.z, mv.to.z) < -eps;
            int kind = mv.kind == gcode::MoveKind::Rapid ? 0 : inside && (outXY(mv.from) || outXY(mv.to)) ? 2 : 1;
            if (states && kind != 0 && (*states)[mi] > 0)
                kind = 2 + (*states)[mi];   // 3 hecho, 4 sin sección, 5 elegida, 6 apartado
            const QPointF a(mv.from.x, mv.from.y), b(mv.to.x, mv.to.y);
            QRectF &box = chunkBox[kind];
            const bool grown = kind == lastKind && a == lastEnd &&
                               (std::max(box.right(), b.x()) - std::min(box.left(), b.x()) > kStdChunkMm ||
                                std::max(box.bottom(), b.y()) - std::min(box.top(), b.y()) > kStdChunkMm);
            if (kind != lastKind || a != lastEnd || grown || full[kind].back().size() >= 512) {
                full[kind].push_back(QPolygonF{a});
                box = QRectF(a, a);
            }
            full[kind].back() << b;
            box.setLeft(std::min(box.left(), b.x()));
            box.setRight(std::max(box.right(), b.x()));
            box.setTop(std::min(box.top(), b.y()));
            box.setBottom(std::max(box.bottom(), b.y()));
            lastKind = kind;
            lastEnd = b;
        }
        if (prog->hasBounds)
            stdBounds_ = stdBounds_.united(QRectF(QPointF(prog->minX, prog->minY), QPointF(prog->maxX, prog->maxY)));
    }
    // Niveles de detalle: quitar los puntos a menos de la tolerancia del último que queda
    for (int kind = 0; kind < kStdKinds; ++kind)
        for (int k = 0; k < kStdLods; ++k) {
            const double tol2 = kStdLodTol[k] * kStdLodTol[k];
            auto &out = paths->lines[kind][k];
            out.reserve(full[kind].size());
            for (const auto &poly : full[kind]) {
                if (k == 0) {
                    out.push_back(poly);
                    paths->points[k] += static_cast<size_t>(poly.size());
                    continue;
                }
                QPolygonF q;
                q << poly.front();
                for (int i = 1; i + 1 < poly.size(); ++i) {
                    const QPointF d = poly[i] - q.back();
                    if (d.x() * d.x() + d.y() * d.y() >= tol2)
                        q << poly[i];
                }
                if (poly.size() > 1)
                    q << poly.back();
                paths->points[k] += static_cast<size_t>(q.size());
                out.push_back(std::move(q));
            }
        }
    stdPaths_ = std::move(paths);
}

void PcbViewer::drawWorkMaterial(QPainter &p)
{
    const auto &m = model_->material();
    const QRectF s = worldToScreen().mapRect(QRectF(0, 0, m.width, m.height));
    p.setPen(QPen(materialColor(m.type).lighter(115), 1.4));
    p.setBrush(Qt::NoBrush);   // el fondo ya se pintó (paintEvent)
    p.drawRect(s);
    // Origen de trabajo: esquina inferior izquierda del material, Z = 0 en su superficie
    const QPointF o = worldToScreen().map(QPointF(0, 0));
    p.setPen(QPen(QColor(255, 255, 255, 220), 1.6));
    p.drawEllipse(o, 6, 6);
    p.drawLine(o + QPointF(-10, 0), o + QPointF(10, 0));
    p.drawLine(o + QPointF(0, -10), o + QPointF(0, 10));
    // Sin rótulos sobre la vista: material y origen van en el navegador y en la ayuda
}

void PcbViewer::drawStock(QPainter &p)
{
    const auto &b = model_->board();
    if (!b.stockDefined)
        return;
    const QRectF stock(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight);
    const QRectF s = worldToScreen().mapRect(stock);
    p.setPen(QPen(QColor(196, 160, 90), 1.2));
    p.setBrush(Qt::NoBrush);   // el fondo ya se pintó (paintEvent)
    p.drawRect(s);
    // Origen de trabajo: esquina inferior izquierda del material, Z=0 en el cobre
    const QPointF o = worldToScreen().map(QPointF(b.stockOrigin.x, b.stockOrigin.y));
    p.setPen(QPen(QColor(255, 255, 255, 220), 1.6));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(o, 6, 6);
    p.drawLine(o + QPointF(-10, 0), o + QPointF(10, 0));
    p.drawLine(o + QPointF(0, -10), o + QPointF(0, 10));
    // Sin rótulos sobre la vista (como en A1): las medidas del material están en el
    // navegador y la cruz ya marca el origen de trabajo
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
    double chipRight = 0, chipTop = height() - 30.0, chipHeight = 22;
    // Indicador de la cara vista: etiqueta grafito con filete del color de acento
    {
        const QString txt = side_ == ViewSide::Top ? QStringLiteral("CARA SUPERIOR")
                                                   : QStringLiteral("CARA INFERIOR · espejada");
        QFont f = font();
        f.setPointSizeF(f.pointSizeF() * 0.9);
        f.setBold(true);
        f.setLetterSpacing(QFont::PercentageSpacing, 106);
        p.setFont(f);
        QFontMetrics fm(f);
        // Abajo a la izquierda: arriba están el navegador y la ventana flotante
        const QRectF box(10, height() - fm.height() - 18, fm.horizontalAdvance(txt) + 20, fm.height() + 8);
        p.setPen(Qt::NoPen);
        const bool dark = theme::viewportBackground().lightness() < 128;
        p.setBrush(dark ? QColor(44, 46, 51, 225) : QColor(255, 255, 255, 230));
        p.drawRoundedRect(box, 4, 4);
        p.setBrush(theme::accent());
        p.drawRoundedRect(QRectF(box.left(), box.top(), 3, box.height()), 1.5, 1.5);
        p.setPen(dark ? QColor(212, 214, 217) : QColor(42, 43, 47));
        p.drawText(box.adjusted(4, 0, 0, 0), Qt::AlignCenter, txt);
        p.setFont(font());
        chipRight = box.right();
        chipTop = box.top();
        chipHeight = box.height();
    }
    const QRectF b = model_->visibleBounds();
    if (b.isNull() || b.width() <= 0)
        return;
    // Recuadro de la caja contenedora y sus dimensiones
    const QRectF s = worldToScreen().mapRect(b);
    // Sin suavizado: un recuadro punteado suavizado de toda la placa costaba varios ms por fotograma
    p.setRenderHint(QPainter::Antialiasing, false);
    p.setPen(QPen(QColor(255, 255, 255, 60), 0, Qt::DotLine));
    p.setBrush(Qt::NoBrush);
    p.drawRect(s);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QColor(230, 230, 230, 200));
    const QString dims = QStringLiteral("%1 × %2 mm").arg(mm(b.width(), 2), mm(b.height(), 2));
    const double room = std::max(40.0, width() / 2.0 - 190 - chipRight);   // sin llegar a la barra de vista
    p.drawText(QRectF(chipRight + 10, chipTop, room, chipHeight), Qt::AlignLeft | Qt::AlignVCenter,
               QFontMetrics(font()).elidedText(dims, Qt::ElideRight, static_cast<int>(room)));
}

// ---------------------------------------------------------------------------
int PcbViewer::programAt(const QPointF &w) const
{
    int best = -1;
    double bestArea = 1e300;
    const double tol = 2.0 / std::max(1e-9, scale_);   // un par de píxeles de holgura
    for (size_t i = 0; i < stdPrograms_.size(); ++i) {
        const auto &p = stdPrograms_[i];
        if (!p || !p->hasBounds)
            continue;
        if (w.x() < p->minX - tol || w.x() > p->maxX + tol || w.y() < p->minY - tol || w.y() > p->maxY + tol)
            continue;
        const double area = (p->maxX - p->minX + tol) * (p->maxY - p->minY + tol);
        if (area < bestArea)
            best = static_cast<int>(i), bestArea = area;
    }
    return best;
}

void PcbViewer::drawProgramDrag(QPainter &p)
{
    if (dragProgram_ < 0 || dragProgram_ >= static_cast<int>(stdPrograms_.size()) || !stdPrograms_[static_cast<size_t>(dragProgram_)])
        return;
    const auto &prog = *stdPrograms_[static_cast<size_t>(dragProgram_)];
    const QTransform t = worldToScreen();
    const QPointF d = dragProgDelta_;
    // Lo que corta, desplazado (los tramos de avance; en programas muy grandes, uno de cada pocos)
    QPainterPath path;
    const size_t step = std::max<size_t>(1, prog.moves.size() / 20000);
    for (size_t i = 0; i < prog.moves.size(); i += step) {
        const auto &mv = prog.moves[i];
        if (mv.kind == gcode::MoveKind::Rapid)
            continue;
        path.moveTo(t.map(QPointF(mv.from.x + d.x(), mv.from.y + d.y())));
        path.lineTo(t.map(QPointF(mv.to.x + d.x(), mv.to.y + d.y())));
    }
    p.setPen(QPen(QColor(41, 128, 185), 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    const QRectF box = t.mapRect(QRectF(QPointF(prog.minX + d.x(), prog.minY + d.y()), QPointF(prog.maxX + d.x(), prog.maxY + d.y())));
    p.setPen(QPen(QColor(41, 128, 185), 1.2, Qt::DashLine));
    p.drawRect(box);
    p.drawText(box.topLeft() + QPointF(4, -6),
               QStringLiteral("X %1  Y %2 mm").arg(d.x(), 0, 'f', 2).arg(d.y(), 0, 'f', 2));
}

void PcbViewer::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    // Modo estándar: Mayús + arrastrar mueve un programa G-code (su colocación)
    if (model_->isStandardMode() && e->button() == Qt::LeftButton && (e->modifiers() & Qt::ShiftModifier)
        && tool_ == Tool::Pan && placing_ < 0) {
        const QPointF w = toWorld(e->position());
        if (const int pi = programAt(w); pi >= 0) {
            dragProgram_ = pi;
            dragStart_ = w;
            dragProgDelta_ = QPointF();
            setCursor(Qt::SizeAllCursor);
            update();
            return;
        }
    }
    // Corte por secciones: colocar o arrastrar fiduciales y mover secciones
    if (model_->isStandardMode() && model_->sectionPlan().enabled && e->button() == Qt::LeftButton && tool_ == Tool::Pan) {
        const QPointF w = toWorld(e->position());
        if (placing_ >= 0) {
            auto plan = model_->sectionPlan();
            if (plan.fiducials.size() < 3)
                plan.fiducials.resize(3, geo::Point(0.0, 0.0));
            plan.fiducials[static_cast<size_t>(placing_)] = geo::Point(w.x(), w.y());
            model_->setSectionPlan(plan);
            if (++placing_ >= 3) {
                setPlacingFiducials(false);
                emit placingFinished();
            }
            update();
            return;
        }
        if (const int f = fiducialAt(e->position()); f >= 0) {
            dragPlan_ = model_->sectionPlan();
            dragFiducial_ = f;
            dragStart_ = w;
            dragOrigin_ = QPointF(dragPlan_.fiducials[static_cast<size_t>(f)].x, dragPlan_.fiducials[static_cast<size_t>(f)].y);
            setCursor(Qt::SizeAllCursor);
            return;
        }
        if (const int s = sectionAt(e->position()); s >= 0) {
            dragPlan_ = model_->sectionPlan();
            dragSection_ = s;
            dragStart_ = w;
            dragOrigin_ = QPointF(dragPlan_.sections[static_cast<size_t>(s)].x0, dragPlan_.sections[static_cast<size_t>(s)].y0);
            selectedSection_ = s;
            emit sectionClicked(s);
            setCursor(Qt::SizeAllCursor);
            update();
            return;
        }
    }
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
    if (dragProgram_ >= 0) {
        dragProgDelta_ = toWorld(e->position()) - dragStart_;
        emit cursorMoved(toWorld(e->position()));
        update();
        return;
    }
    if (dragSection_ >= 0 || dragFiducial_ >= 0) {
        const QPointF d = toWorld(e->position()) - dragStart_;
        const auto &m = model_->material();
        if (dragFiducial_ >= 0) {
            dragPlan_.fiducials[static_cast<size_t>(dragFiducial_)] =
                geo::Point(std::clamp(dragOrigin_.x() + d.x(), 0.0, m.width), std::clamp(dragOrigin_.y() + d.y(), 0.0, m.height));
        } else {
            auto &s = dragPlan_.sections[static_cast<size_t>(dragSection_)];
            // Dentro de la placa (si cabe)
            s.x0 = std::clamp(dragOrigin_.x() + d.x(), 0.0, std::max(0.0, m.width - s.w));
            s.y0 = std::clamp(dragOrigin_.y() + d.y(), 0.0, std::max(0.0, m.height - s.h));
        }
        emit cursorMoved(toWorld(e->position()));
        update();
        return;
    }
    if (panning_) {
        lastInteraction_.start();
        origin_ += QPointF(e->pos() - lastMouse_);
        userView_ = true;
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
    if (dragProgram_ >= 0) {
        const int pi = dragProgram_;
        const QPointF d = dragProgDelta_;
        dragProgram_ = -1;
        setCursor(Qt::ArrowCursor);
        update();
        if (std::hypot(d.x(), d.y()) > 1e-3)
            emit programDragged(pi, d.x(), d.y());
        return;
    }
    if (dragSection_ >= 0 || dragFiducial_ >= 0) {
        // Al soltar se guarda (y se recalcula qué trayectorias corta cada sección)
        const calib::SectionPlan plan = dragPlan_;
        dragSection_ = dragFiducial_ = -1;
        setCursor(Qt::ArrowCursor);
        model_->setSectionPlan(plan);
        update();
        return;
    }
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
    lastInteraction_.start();
    zoomAt(e->position(), std::pow(1.2, steps));
    e->accept();
}

void PcbViewer::keyPressEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Escape && placing_ >= 0) {
        setPlacingFiducials(false);
        emit placingFinished();
        return;
    }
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
    // Se conserva el encuadre del usuario; mientras no lo haya movido, se reajusta al tamaño nuevo
    if (!fittedOnce_ || !userView_)
        fitToContent();
}

} // namespace adza::app
