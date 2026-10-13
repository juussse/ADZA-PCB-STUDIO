// SPDX-License-Identifier: MIT
#include "ProjectModel.h"

#include <algorithm>
#include <cmath>

namespace adza::app {

using layers::LayerFunction;

QColor defaultColor(LayerFunction f)
{
    switch (f) {
    case LayerFunction::TopCopper: return QColor(214, 86, 64);
    case LayerFunction::BottomCopper: return QColor(66, 133, 244);
    case LayerFunction::InnerCopper: return QColor(186, 104, 200);
    case LayerFunction::TopSolderMask: return QColor(46, 160, 90);
    case LayerFunction::BottomSolderMask: return QColor(38, 128, 110);
    case LayerFunction::TopSilkscreen: return QColor(240, 240, 235);
    case LayerFunction::BottomSilkscreen: return QColor(200, 200, 160);
    case LayerFunction::TopPaste: return QColor(150, 150, 150);
    case LayerFunction::BottomPaste: return QColor(120, 120, 120);
    case LayerFunction::BoardOutline: return QColor(255, 210, 60);
    case LayerFunction::Drill:
    case LayerFunction::DrillPlated: return QColor(230, 230, 230);
    case LayerFunction::DrillNonPlated: return QColor(255, 140, 200);
    case LayerFunction::Other: return QColor(140, 160, 180);
    case LayerFunction::Unknown: return QColor(170, 170, 170);
    }
    return Qt::gray;
}

int drawOrder(LayerFunction f)
{
    switch (f) {
    case LayerFunction::BottomPaste: return 0;
    case LayerFunction::BottomSilkscreen: return 1;
    case LayerFunction::BottomSolderMask: return 2;
    case LayerFunction::BottomCopper: return 3;
    case LayerFunction::InnerCopper: return 4;
    case LayerFunction::Unknown: return 5;
    case LayerFunction::Other: return 5;
    case LayerFunction::TopCopper: return 6;
    case LayerFunction::TopSolderMask: return 7;
    case LayerFunction::TopSilkscreen: return 8;
    case LayerFunction::TopPaste: return 9;
    case LayerFunction::Drill:
    case LayerFunction::DrillPlated:
    case LayerFunction::DrillNonPlated: return 10;
    case LayerFunction::BoardOutline: return 11;
    }
    return 5;
}

namespace {
double defaultOpacity(LayerFunction f)
{
    switch (f) {
    case LayerFunction::TopSolderMask:
    case LayerFunction::BottomSolderMask:
    case LayerFunction::TopPaste:
    case LayerFunction::BottomPaste: return 0.35;
    case LayerFunction::Drill:
    case LayerFunction::DrillPlated:
    case LayerFunction::DrillNonPlated:
    case LayerFunction::BoardOutline: return 1.0;
    default: return 0.75;
    }
}
} // namespace

QColor operationColor(cam::OperationType t)
{
    switch (t) {
    case cam::OperationType::Isolation: return QColor(0, 230, 255);
    case cam::OperationType::Clearing: return QColor(255, 120, 230);
    case cam::OperationType::Drilling: return QColor(255, 255, 255);
    case cam::OperationType::Contour: return QColor(255, 200, 0);
    case cam::OperationType::LaserExpose: return QColor(170, 255, 90);
    }
    return Qt::white;
}

const char *statusName(OpStatus s)
{
    switch (s) {
    case OpStatus::NotGenerated: return "Sin generar";
    case OpStatus::Generating: return "Generando…";
    case OpStatus::Ready: return "Generada";
    case OpStatus::Stale: return "Desactualizada";
    }
    return "?";
}

QTransform toQTransform(const geo::Transform2D &t)
{
    // QTransform(m11, m12, m21, m22, dx, dy): x' = m11·x + m21·y + dx ; y' = m12·x + m22·y + dy
    return QTransform(t.a, t.c, t.b, t.d, t.tx, t.ty);
}

// ---------------------------------------------------------------------------
// Capas
// ---------------------------------------------------------------------------
void ProjectModel::addLayers(const QList<ImportedLayer> &imported)
{
    for (const auto &l : imported) {
        LayerItem it;
        it.source = l;
        it.function = l.detected.function;
        it.color = defaultColor(it.function);
        it.opacity = defaultOpacity(it.function);
        // Capas auxiliares (máscara, pasta, serigrafía inferior) ocultas por defecto
        using LF = LayerFunction;
        it.visible = !(it.function == LF::TopPaste || it.function == LF::BottomPaste
                       || it.function == LF::BottomSilkscreen || it.function == LF::BottomSolderMask
                       || it.function == LF::TopSolderMask || it.function == LF::Other);
        layers_.append(std::move(it));
    }
    recomputePlacedBounds();
    invalidateOperations();
    setModified(true);
    emit layersReset();
}

void ProjectModel::removeLayer(int index)
{
    if (index < 0 || index >= count())
        return;
    layers_.removeAt(index);
    recomputePlacedBounds();
    invalidateOperations();
    setModified(true);
    emit layersReset();
}

void ProjectModel::clear()
{
    layers_.clear();
    recomputePlacedBounds();
    invalidateOperations();
    setModified(true);
    emit layersReset();
}

void ProjectModel::setVisible(int index, bool v)
{
    if (index < 0 || index >= count() || layers_[index].visible == v)
        return;
    layers_[index].visible = v;
    setModified(true);
    emit layerChanged(index);
}

void ProjectModel::setColor(int index, const QColor &c)
{
    if (index < 0 || index >= count())
        return;
    layers_[index].color = c;
    setModified(true);
    emit layerChanged(index);
}

void ProjectModel::setOpacity(int index, double o)
{
    if (index < 0 || index >= count())
        return;
    layers_[index].opacity = std::clamp(o, 0.05, 1.0);
    setModified(true);
    emit layerChanged(index);
}

void ProjectModel::setFunction(int index, LayerFunction f)
{
    if (index < 0 || index >= count())
        return;
    auto &l = layers_[index];
    if (l.function == f)
        return;
    const bool colorWasDefault = l.color == defaultColor(l.function);
    l.function = f;
    l.functionAssignedManually = f != l.source.detected.function;
    if (colorWasDefault)
        l.color = defaultColor(f);
    invalidateOperations();
    setModified(true);
    emit layerChanged(index);
}

void ProjectModel::recomputePlacedBounds()
{
    placedBounds_.clear();
    placedCenterline_.clear();
    const bool identity = placement_.isIdentity();
    const QTransform qt = placementTransform();
    const auto gt = placement_.transform();
    for (const auto &l : layers_) {
        const auto &s = l.source;
        if (identity) {
            placedBounds_.append(s.bounds);
            placedCenterline_.append(s.centerlineBounds.isValid() ? s.centerlineBounds : s.bounds);
            continue;
        }
        QRectF b = qt.map(s.fill).boundingRect();
        if (!s.hairlines.isEmpty())
            b = b.isNull() ? qt.map(s.hairlines).boundingRect() : b.united(qt.map(s.hairlines).boundingRect());
        if (s.fill.isEmpty() && s.hairlines.isEmpty())
            b = qt.mapRect(s.bounds);
        placedBounds_.append(b);
        // Línea central exacta del contorno (para la caja del diseño)
        geo::BBox cb;
        if (s.gerber)
            for (const auto &st : s.gerber->strokes)
                for (const auto &p : st.points)
                    cb.extend(gt.apply(p));
        placedCenterline_.append(cb.valid ? QRectF(QPointF(cb.minX, cb.minY), QPointF(cb.maxX, cb.maxY)) : b);
    }
}

QRectF ProjectModel::placedBounds(int index) const
{
    return index >= 0 && index < placedBounds_.size() ? placedBounds_[index] : QRectF();
}

QRectF ProjectModel::visibleBounds() const
{
    QRectF r;
    for (int i = 0; i < count(); ++i)
        if (layers_[i].visible && placedBounds_[i].isValid())
            r = r.isNull() ? placedBounds_[i] : r.united(placedBounds_[i]);
    return r;
}

QRectF ProjectModel::allBounds() const
{
    QRectF r;
    for (int i = 0; i < count(); ++i)
        if (placedBounds_[i].isValid())
            r = r.isNull() ? placedBounds_[i] : r.united(placedBounds_[i]);
    return r;
}

QList<int> ProjectModel::drawingOrder() const
{
    QList<int> idx;
    for (int i = 0; i < count(); ++i)
        idx << i;
    std::stable_sort(idx.begin(), idx.end(),
                     [&](int a, int b) { return drawOrder(layers_[a].function) < drawOrder(layers_[b].function); });
    return idx;
}

// ---------------------------------------------------------------------------
// Placa y colocación
// ---------------------------------------------------------------------------
void ProjectModel::setBoard(const board::BoardSetup &b)
{
    board_ = b;
    invalidateOperations();
    setModified(true);
    emit boardChanged();
}

bool ProjectModel::hasOutline() const
{
    for (const auto &l : layers_)
        if (l.function == LayerFunction::BoardOutline && l.source.bounds.isValid())
            return true;
    return false;
}

QRectF ProjectModel::designBounds() const
{
    QRectF r;
    for (int i = 0; i < count(); ++i)
        if (layers_[i].function == LayerFunction::BoardOutline && placedCenterline_[i].isValid())
            r = r.isNull() ? placedCenterline_[i] : r.united(placedCenterline_[i]);
    return r.isNull() ? allBounds() : r;
}

QPointF ProjectModel::unplacedDesignCenter() const
{
    QRectF r;
    for (const auto &l : layers_) {
        const QRectF b = l.function == LayerFunction::BoardOutline && l.source.centerlineBounds.isValid()
                             ? l.source.centerlineBounds
                             : l.source.bounds;
        if (b.isValid() && (l.function == LayerFunction::BoardOutline || r.isNull()))
            r = r.isNull() ? b : r.united(b);
    }
    return r.isNull() ? QPointF() : r.center();
}

bool ProjectModel::setPlacement(const board::DesignPlacement &p)
{
    board::DesignPlacement onlyLock = placement_;
    onlyLock.locked = p.locked;
    const bool justLock = onlyLock.rotationDeg == p.rotationDeg && onlyLock.offsetX == p.offsetX
                       && onlyLock.offsetY == p.offsetY && onlyLock.pivot.x == p.pivot.x
                       && onlyLock.pivot.y == p.pivot.y;
    if (placement_.locked && !justLock)
        return false;
    const bool geometryChanged = !justLock;
    placement_ = p;
    if (geometryChanged) {
        recomputePlacedBounds();
        invalidateOperations();
    }
    setModified(true);
    emit placementChanged();
    return true;
}

QString ProjectModel::notFabricatedReason(int index) const
{
    if (index < 0 || index >= count())
        return {};
    const auto f = layers_[index].function;
    if (f == LayerFunction::InnerCopper)
        return QStringLiteral("Las capas internas no se pueden fabricar por fresado");
    if (board_.sides == board::Sides::Single) {
        const bool usesTop = board_.singleSidedCopper == board::CopperSide::Top;
        if ((f == LayerFunction::TopCopper && !usesTop) || (f == LayerFunction::BottomCopper && usesTop))
            return QStringLiteral("Placa de una cara: solo se fabrica el cobre %1")
                .arg(usesTop ? QStringLiteral("superior") : QStringLiteral("inferior"));
    }
    return {};
}

bool ProjectModel::isFabricated(int index) const
{
    return notFabricatedReason(index).isEmpty();
}

// ---------------------------------------------------------------------------
// Operaciones
// ---------------------------------------------------------------------------
void ProjectModel::invalidateOperations()
{
    for (int i = 0; i < ops_.size(); ++i) {
        auto &op = ops_[i];
        if (op.status == OpStatus::Ready || op.status == OpStatus::Generating) {
            op.status = OpStatus::Stale;
            ++op.revision; // descarta cálculos en curso
            emit operationChanged(i);
        }
    }
}

int ProjectModel::addOperation(const cam::OperationSpec &spec)
{
    OperationItem it;
    it.spec = spec;
    if (it.spec.id.empty())
        it.spec.id = tools::newToolId();
    ops_.append(it);
    setModified(true);
    emit operationsChanged();
    return static_cast<int>(ops_.size()) - 1;
}

int ProjectModel::duplicateOperation(int i)
{
    if (i < 0 || i >= ops_.size())
        return -1;
    OperationItem it;
    it.spec = ops_[i].spec;
    it.spec.id = tools::newToolId();
    it.spec.name += " (copia)";
    ops_.insert(i + 1, it);
    setModified(true);
    emit operationsChanged();
    return i + 1;
}

void ProjectModel::removeOperation(int i)
{
    if (i < 0 || i >= ops_.size())
        return;
    ops_.removeAt(i);
    setModified(true);
    emit operationsChanged();
}

void ProjectModel::moveOperation(int from, int to)
{
    if (from < 0 || from >= ops_.size() || to < 0 || to >= ops_.size() || from == to)
        return;
    ops_.move(from, to);
    setModified(true);
    emit operationsChanged();
}

void ProjectModel::setOperationSpec(int i, const cam::OperationSpec &spec)
{
    if (i < 0 || i >= ops_.size())
        return;
    auto &op = ops_[i];
    op.spec = spec;
    ++op.revision;
    if (op.status != OpStatus::NotGenerated)
        op.status = OpStatus::Stale;
    setModified(true);
    emit operationChanged(i);
}

void ProjectModel::setOperationEnabled(int i, bool enabled)
{
    if (i < 0 || i >= ops_.size() || ops_[i].spec.enabled == enabled)
        return;
    ops_[i].spec.enabled = enabled; // no invalida las trayectorias
    setModified(true);
    emit operationChanged(i);
}

void ProjectModel::markGenerating(int i)
{
    if (i < 0 || i >= ops_.size())
        return;
    ops_[i].status = OpStatus::Generating;
    emit operationChanged(i);
}

bool ProjectModel::setOperationResult(int i, quint64 revision, std::shared_ptr<const cam::OperationResult> r,
                                      std::shared_ptr<const ToolpathGraphics> g)
{
    if (i < 0 || i >= ops_.size() || ops_[i].revision != revision)
        return false;
    if (!g && r)
        g = std::make_shared<ToolpathGraphics>(buildGraphics(*r));
    ops_[i].result = std::move(r);
    ops_[i].graphics = std::move(g);
    ops_[i].status = OpStatus::Ready;
    emit operationChanged(i);
    return true;
}

int ProjectModel::indexOfOperation(const std::string &id) const
{
    for (int i = 0; i < ops_.size(); ++i)
        if (ops_[i].spec.id == id)
            return i;
    return -1;
}

Diagnostics ProjectModel::sequenceDiagnostics() const
{
    std::vector<cam::OperationSpec> specs;
    for (const auto &o : ops_)
        specs.push_back(o.spec);
    return cam::checkSequence(specs);
}

// ---------------------------------------------------------------------------
void ProjectModel::setModified(bool m)
{
    if (modified_ == m)
        return;
    modified_ = m;
    emit modifiedChanged(m);
}

void ProjectModel::reset(const QList<LayerItem> &layers, const board::BoardSetup &b,
                         const board::DesignPlacement &placement, const QList<cam::OperationSpec> &ops)
{
    layers_ = layers;
    board_ = b;
    placement_ = placement;
    ops_.clear();
    for (const auto &s : ops) {
        OperationItem it;
        it.spec = s;
        ops_.append(it);
    }
    recomputePlacedBounds();
    emit layersReset();
    emit boardChanged();
    emit placementChanged();
    emit operationsChanged();
    setModified(false);
}

} // namespace adza::app
