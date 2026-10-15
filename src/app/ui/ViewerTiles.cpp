// SPDX-License-Identifier: MIT
#include "ViewerTiles.h"

#include "services/ToolpathGraphics.h"

#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cmath>

namespace adza::app::tiles {

namespace {
constexpr int kMaxGrid = 256;
constexpr int kChunk = 64;          // puntos por trozo de polilínea
constexpr double kFlatten = 200;    // las curvas se aplanan con 1/200 mm de precisión

QRectF boxOf(const QPolygonF &p)
{
    return p.boundingRect();
}
} // namespace

// ---------------------------------------------------------------------------
// Índice por zonas
// ---------------------------------------------------------------------------
void Indexed::build(std::vector<Item> items)
{
    items_ = std::move(items);
    cells_.clear();
    big_.clear();
    bounds_ = QRectF();
    for (const auto &it : items_)
        bounds_ = bounds_.isNull() ? it.box : bounds_.united(it.box);
    if (items_.empty())
        return;
    const double w = std::max(bounds_.width(), 1e-6), h = std::max(bounds_.height(), 1e-6);
    const double target = std::clamp(static_cast<double>(items_.size()), 16.0, 65536.0);
    gx_ = std::clamp(static_cast<int>(std::lround(std::sqrt(target * w / h))), 1, kMaxGrid);
    gy_ = std::clamp(static_cast<int>(std::lround(target / gx_)), 1, kMaxGrid);
    cw_ = w / gx_;
    ch_ = h / gy_;
    cells_.assign(static_cast<size_t>(gx_) * gy_, {});
    for (int k = 0; k < static_cast<int>(items_.size()); ++k) {
        const QRectF &b = items_[static_cast<size_t>(k)].box;
        const int i0 = std::clamp(static_cast<int>((b.left() - bounds_.left()) / cw_), 0, gx_ - 1);
        const int i1 = std::clamp(static_cast<int>((b.right() - bounds_.left()) / cw_), 0, gx_ - 1);
        const int j0 = std::clamp(static_cast<int>((b.top() - bounds_.top()) / ch_), 0, gy_ - 1);
        const int j1 = std::clamp(static_cast<int>((b.bottom() - bounds_.top()) / ch_), 0, gy_ - 1);
        if (static_cast<long long>(i1 - i0 + 1) * (j1 - j0 + 1) * 2 > static_cast<long long>(gx_) * gy_) {
            big_.push_back(k);
            continue;
        }
        for (int j = j0; j <= j1; ++j)
            for (int i = i0; i <= i1; ++i)
                cells_[static_cast<size_t>(j) * gx_ + i].push_back(k);
    }
}

void Indexed::query(const QRectF &r, std::vector<int> &out) const
{
    out.clear();
    if (items_.empty() || !r.intersects(bounds_.adjusted(-1e-9, -1e-9, 1e-9, 1e-9)))
        return;
    const int i0 = std::clamp(static_cast<int>(std::floor((r.left() - bounds_.left()) / cw_)), 0, gx_ - 1);
    const int i1 = std::clamp(static_cast<int>(std::floor((r.right() - bounds_.left()) / cw_)), 0, gx_ - 1);
    const int j0 = std::clamp(static_cast<int>(std::floor((r.top() - bounds_.top()) / ch_)), 0, gy_ - 1);
    const int j1 = std::clamp(static_cast<int>(std::floor((r.bottom() - bounds_.top()) / ch_)), 0, gy_ - 1);
    for (int j = j0; j <= j1; ++j)
        for (int i = i0; i <= i1; ++i)
            for (int k : cells_[static_cast<size_t>(j) * gx_ + i])
                out.push_back(k);
    out.insert(out.end(), big_.begin(), big_.end());
    std::sort(out.begin(), out.end());
    out.erase(std::unique(out.begin(), out.end()), out.end());
    // La rejilla es aproximada: se comprueba la caja de cada uno
    out.erase(std::remove_if(out.begin(), out.end(),
                             [&](int k) {
                                 const QRectF &b = items_[static_cast<size_t>(k)].box;
                                 return b.right() < r.left() || b.left() > r.right() || b.bottom() < r.top()
                                        || b.top() > r.bottom();
                             }),
              out.end());
}

Indexed indexPath(const QPainterPath &path, const QTransform &t, bool closed)
{
    Indexed ix;
    if (path.isEmpty()) {
        ix.build({});
        return ix;
    }
    // Las curvas (círculos de los taladros…) se aplanan a escala ampliada para que no
    // se vean poligonales al acercarse
    const QTransform up = t * QTransform::fromScale(kFlatten, kFlatten);
    const QList<QPolygonF> polys = path.toSubpathPolygons(up);
    std::vector<Indexed::Item> items;
    items.reserve(static_cast<size_t>(polys.size()));
    auto add = [&](QPolygonF p) {
        for (QPointF &q : p)
            q /= kFlatten;
        QRectF b = boxOf(p);
        items.push_back({std::move(p), b});
    };
    for (const QPolygonF &p : polys) {
        if (p.size() < 2)
            continue;
        if (closed || p.size() <= kChunk) {
            add(p);
            continue;
        }
        // Polilínea larga: en trozos (comparten el punto de unión), cada uno con su caja
        for (qsizetype a = 0; a < p.size() - 1; a += kChunk - 1)
            add(p.mid(a, std::min<qsizetype>(kChunk, p.size() - a)));
    }
    ix.build(std::move(items));
    return ix;
}

std::shared_ptr<const LayerGeom> buildLayer(const QPainterPath &fill, const QPainterPath &hairlines)
{
    auto g = std::make_shared<LayerGeom>();
    g->fill = indexPath(fill, QTransform(), true);
    g->lines = indexPath(hairlines, QTransform(), false);
    return g;
}

std::shared_ptr<const OpGeom> buildOp(const ToolpathGraphics &tg)
{
    auto g = std::make_shared<OpGeom>();
    const QTransform id;
    g->cuts = indexPath(tg.cuts, id, false);
    g->drills = indexPath(tg.drills, id, true);
    g->conflicts = indexPath(tg.conflicts, id, true);
    g->residual = indexPath(tg.residual, id, true);
    g->outOfBounds = indexPath(tg.outOfBounds, id, true);
    g->drillCenters = std::vector<QPointF>(tg.drillCenters.begin(), tg.drillCenters.end());
    g->toolWidth = tg.toolWidth;
    g->firstPoint = tg.firstPoint;
    g->hasFirstPoint = tg.hasFirstPoint;
    QRectF b;
    for (const Indexed *ix : {&g->cuts, &g->drills, &g->conflicts, &g->residual, &g->outOfBounds})
        if (!ix->empty())
            b = b.isNull() ? ix->bounds() : b.united(ix->bounds());
    for (const QPointF &c : g->drillCenters)
        b = b.isNull() ? QRectF(c, QSizeF(1e-6, 1e-6)) : b.united(QRectF(c, QSizeF(1e-6, 1e-6)));
    g->bounds = b;
    return g;
}

QRectF worldRect(const QRect &dev, double s, double mirror)
{
    const double xa = dev.left() / (mirror * s), xb = (dev.right() + 1) / (mirror * s);
    const double ya = -(dev.bottom() + 1) / s, yb = -dev.top() / s;
    return QRectF(QPointF(std::min(xa, xb), ya), QPointF(std::max(xa, xb), yb));
}

// ---------------------------------------------------------------------------
// Dibujo de una zona
// ---------------------------------------------------------------------------
namespace {
void renderPart(QPainter &p, const Scene &sc, double s, double mirror, const QRect &dev, const QRect &part, double dpr);
}

QImage renderRegion(const Scene &sc, double s, double mirror, const QRect &dev, double dpr)
{
    QImage img(dev.size(), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    if (dev.isEmpty() || s <= 0)
        return img;
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    // Una zona grande se dibuja por trozos: cada uno solo con la geometría que le toca
    constexpr int kPart = 256;
    for (int y = dev.top(); y <= dev.bottom(); y += kPart)
        for (int x = dev.left(); x <= dev.right(); x += kPart) {
            const QRect part = QRect(x, y, kPart, kPart).intersected(dev);
            p.setClipRect(part.translated(-dev.topLeft()));
            renderPart(p, sc, s, mirror, dev, part, dpr);
        }
    return img;
}

namespace {
void renderPart(QPainter &p, const Scene &sc, double s, double mirror, const QRect &dev, const QRect &part, double dpr)
{
    const QTransform tr(mirror * s, 0, 0, -s, -dev.left(), -dev.top());
    const QRectF w = worldRect(part, s, mirror);
    const double mmPerPx = 1.0 / s;
    std::vector<int> idx;
    auto polyPath = [&](const Indexed &ix, const std::vector<int> &which) {
        QPainterPath path;
        path.setFillRule(Qt::WindingFill);
        for (int k : which) {
            path.addPolygon(ix.items()[static_cast<size_t>(k)].pts);
            path.closeSubpath();
        }
        return path;
    };

    // Capas
    for (const auto &l : sc.layers) {
        if (!l.g)
            continue;
        const double m = 3 * dpr * mmPerPx;
        // Zona en coordenadas de la capa (antes de colocarla)
        const QRectF q = l.placement.isIdentity() ? w.adjusted(-m, -m, m, m)
                                                  : l.placement.inverted().mapRect(w.adjusted(-m, -m, m, m));
        p.setTransform(l.placement * tr);
        p.setOpacity(l.opacity);
        l.g->fill.query(q, idx);
        if (!idx.empty()) {
            const QPainterPath path = polyPath(l.g->fill, idx);
            if (l.drill) {
                // Taladros: relleno oscuro (agujero) con borde de color
                QPen edge(l.color, 1.2 * dpr);
                edge.setCosmetic(true);
                p.setPen(edge);
                p.setBrush(QColor(12, 12, 14));
                p.drawPath(path);
            } else {
                p.fillPath(path, l.color);
            }
        }
        l.g->lines.query(q, idx);
        if (!idx.empty()) {
            QPen pen(l.color, 1.2 * dpr);
            pen.setCosmetic(true);
            p.setPen(pen);
            p.setBrush(Qt::NoBrush);
            for (int k : idx)
                p.drawPolyline(l.g->lines.items()[static_cast<size_t>(k)].pts);
        }
    }
    p.setOpacity(1);

    // Trayectorias
    for (const auto &o : sc.ops) {
        if (!o.g)
            continue;
        const OpGeom &g = *o.g;
        const QColor c = o.color;
        const double m = (sc.showToolWidth ? g.toolWidth / 2 : 0) + 4 * dpr * mmPerPx;
        const QRectF q = w.adjusted(-m, -m, m, m);
        if (!q.intersects(g.bounds.adjusted(-m, -m, m, m)))
            continue;
        p.setTransform(tr);
        p.setBrush(Qt::NoBrush);
        g.cuts.query(q, idx);
        // Ancho barrido por la herramienta (en mm reales)
        if (sc.showToolWidth && g.toolWidth > 0 && !idx.empty()) {
            QColor wc = c;
            wc.setAlpha(o.selected ? 70 : 35);
            p.setPen(QPen(wc, g.toolWidth, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            for (int k : idx)
                p.drawPolyline(g.cuts.items()[static_cast<size_t>(k)].pts);
        }
        QPen pen(c, (o.selected ? 1.8 : 1.0) * dpr, o.stale ? Qt::DashLine : Qt::SolidLine);
        pen.setCosmetic(true);
        p.setPen(pen);
        for (int k : idx)
            p.drawPolyline(g.cuts.items()[static_cast<size_t>(k)].pts);
        g.drills.query(q, idx);
        for (int k : idx)
            p.drawPolygon(g.drills.items()[static_cast<size_t>(k)].pts);
        // Zonas problemáticas
        p.setPen(Qt::NoPen);
        const struct {
            const Indexed *ix;
            QColor col;
        } zones[] = {{&g.conflicts, QColor(255, 40, 40, 170)},
                     {&g.residual, QColor(255, 150, 0, 150)},
                     {&g.outOfBounds, QColor(255, 0, 255, 170)}};
        for (const auto &z : zones) {
            z.ix->query(q, idx);
            if (!idx.empty())
                p.fillPath(polyPath(*z.ix, idx), z.col);
        }
        // Cruces en los taladros (en píxeles)
        if (!g.drillCenters.empty()) {
            p.resetTransform();
            p.setPen(QPen(c, 1 * dpr));
            const double a = 3 * dpr;
            for (const QPointF &dc : g.drillCenters) {
                if (!q.contains(dc))
                    continue;
                const QPointF sp = tr.map(dc);
                p.drawLine(sp + QPointF(-a, 0), sp + QPointF(a, 0));
                p.drawLine(sp + QPointF(0, -a), sp + QPointF(0, a));
            }
        }
    }
}
} // namespace

} // namespace adza::app::tiles
