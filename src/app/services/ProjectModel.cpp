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
    case cam::OperationType::WorkAreaCut: return QColor(120, 200, 255);
    case cam::OperationType::LaserExpose: return QColor(170, 255, 90);
    case cam::OperationType::Pause: return QColor(255, 170, 40);
    case cam::OperationType::Fiducials: return QColor(255, 90, 90);
    case cam::OperationType::LaserRefHole: return QColor(255, 140, 200);
    }
    return Qt::white;
}

QColor operationAccent(cam::OperationType t)
{
    switch (t) {
    case cam::OperationType::Isolation: return QColor(0x3F, 0xB6, 0xC9);
    case cam::OperationType::Clearing: return QColor(0x7F, 0xC9, 0x7F);
    case cam::OperationType::Drilling: return QColor(0xE8, 0xC5, 0x47);
    case cam::OperationType::Contour: return QColor(0xE0, 0x7A, 0x3A);
    case cam::OperationType::WorkAreaCut: return QColor(0x4F, 0x9D, 0xD6);
    case cam::OperationType::LaserExpose: return QColor(0xD9, 0x6C, 0x9A);
    case cam::OperationType::Pause: return QColor(0x8A, 0x94, 0xA6);
    case cam::OperationType::Fiducials: return QColor(0x9C, 0x7B, 0xD6);
    case cam::OperationType::LaserRefHole: return QColor(0xC0, 0x6C, 0xD9);
    }
    return QColor(0x8A, 0x94, 0xA6);
}

QString operationDescription(cam::OperationType t)
{
    switch (t) {
    case cam::OperationType::Isolation: return QStringLiteral("Fresa alrededor de pistas y pads");
    case cam::OperationType::Clearing: return QStringLiteral("Retira el cobre sobrante de una zona");
    case cam::OperationType::Drilling: return QStringLiteral("Agujeros con las brocas de la biblioteca");
    case cam::OperationType::Contour: return QStringLiteral("Recorta la placa, con pestañas de sujeción");
    case cam::OperationType::WorkAreaCut: return QStringLiteral("Recorta el área de trabajo de una placa grande");
    case cam::OperationType::LaserExpose: return QStringLiteral("Resina para la corrosión o pads de la máscara");
    case cam::OperationType::Pause: return QStringLiteral("Detiene el programa (M0) tras la seleccionada");
    case cam::OperationType::Fiducials: return QStringLiteral("Marcas para alinear la segunda cara");
    case cam::OperationType::LaserRefHole: return QStringLiteral("Agujero fino para fijar el origen del láser");
    }
    return {};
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
void ProjectModel::setWorkMode(board::WorkMode m)
{
    if (m == mode_)
        return;
    mode_ = m;
    setModified(true);
    emit workModeChanged(m);
}

void ProjectModel::setMaterial(const board::WorkMaterial &m)
{
    if (m == material_)
        return;
    material_ = m;
    setModified(true);
    emit materialChanged();
}

void ProjectModel::addGcodePrograms(const QList<GcodeSource> &files)
{
    if (files.isEmpty())
        return;
    // Los nuevos, con la colocación del primero (los de Fusion suelen compartir el origen)
    const gcode::JobTransform t = jobTransform();
    for (auto g : files) {
        g.transform = t;
        gcode_.append(g);
    }
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::replaceGcodeProgram(int index, const GcodeSource &src, const calib::SectionPlan *plan)
{
    if (index < 0 || index >= gcode_.size())
        return;
    gcode_[index] = src;
    if (plan)
        calib_.sections = *plan;
    setModified(true);
    if (plan)
        emit sectionsChanged();
    emit gcodeChanged();
}

void ProjectModel::removeGcodeProgram(int index)
{
    if (index < 0 || index >= gcode_.size())
        return;
    gcode_.removeAt(index);
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::moveGcodeProgram(int from, int to)
{
    if (from < 0 || from >= gcode_.size() || to < 0 || to >= gcode_.size() || from == to)
        return;
    gcode_.move(from, to);
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::clearGcodePrograms()
{
    if (gcode_.isEmpty())
        return;
    gcode_.clear();
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::setSectionPlan(const calib::SectionPlan &p)
{
    calib_.sections = p;
    setModified(true);
    emit sectionsChanged();
}

const gcode::JobTransform &ProjectModel::jobTransform() const
{
    return gcode_.isEmpty() ? jobTransform_ : gcode_.front().transform;
}

const gcode::JobTransform &ProjectModel::programTransform(int index) const
{
    return index >= 0 && index < gcode_.size() ? gcode_[index].transform : jobTransform();
}

void ProjectModel::setJobTransform(const gcode::JobTransform &t)
{
    bool changed = !(t == jobTransform_);
    jobTransform_ = t;   // la de los programas que se abran después
    for (auto &g : gcode_)
        if (!(g.transform == t)) {
            g.transform = t;
            changed = true;
        }
    if (!changed)
        return;
    setModified(true);
    emit jobTransformChanged();
}

void ProjectModel::setProgramTransform(int index, const gcode::JobTransform &t)
{
    if (index < 0 || index >= gcode_.size() || gcode_[index].transform == t)
        return;
    gcode_[index].transform = t;
    setModified(true);
    emit jobTransformChanged();
}

calib::ProjectCalibration ProjectModel::persistentCalibration() const
{
    calib::ProjectCalibration c = calib_;
    if (rehearsal_) {
        calib::applyShopState(c.sections, realShop_);
        c.sides[0] = realSides_[0], c.sides[1] = realSides_[1];
    }
    c.allowSimulatedMaps = false;
    return c;
}

void ProjectModel::beginRehearsal(bool copyReal)
{
    if (rehearsal_)
        return;
    realShop_ = calib::extractShopState(calib_.sections);
    realSides_[0] = calib_.sides[0], realSides_[1] = calib_.sides[1];
    rehearsal_ = true;
    if (!copyReal)
        calib::applyShopState(calib_.sections, calib::SectionShopState());
    emit rehearsalChanged(true);
    emit sectionsChanged();
}

void ProjectModel::endRehearsal()
{
    if (!rehearsal_)
        return;
    calib::applyShopState(calib_.sections, realShop_);
    // Lo medido en el ensayo (mapa de alturas, fiduciales, bordes) se descarta: vuelve lo real
    calib_.sides[0] = realSides_[0], calib_.sides[1] = realSides_[1];
    realSides_[0] = calib::SideCalibration();
    realSides_[1] = calib::SideCalibration();
    rehearsal_ = false;
    realShop_ = calib::SectionShopState();
    emit rehearsalChanged(false);
    emit sectionsChanged();
    emit calibrationChanged();
}

QStringList ProjectModel::placementGroups() const
{
    QStringList g;
    for (const auto &s : gcode_)
        if (!s.group.isEmpty() && !g.contains(s.group))
            g << s.group;
    return g;
}

gcode::JobTransform ProjectModel::groupTransform(const QString &group) const
{
    for (const auto &s : gcode_)
        if (!group.isEmpty() && s.group == group)
            return s.groupTransform;
    return {};
}

void ProjectModel::setProgramGroup(int index, const QString &group)
{
    if (index < 0 || index >= gcode_.size() || gcode_[index].group == group)
        return;
    const gcode::JobTransform t = groupTransform(group);
    gcode_[index].group = group;
    gcode_[index].groupTransform = group.isEmpty() ? gcode::JobTransform{} : t;
    setModified(true);
    emit gcodeChanged();
    emit jobTransformChanged();
}

void ProjectModel::setProgramTabs(int index, bool on, int count, double length, double height)
{
    if (index < 0 || index >= gcode_.size())
        return;
    auto &g = gcode_[index];
    if (g.tabs == on && g.tabCount == count && g.tabLength == length && g.tabHeight == height)
        return;
    g.tabs = on, g.tabCount = count, g.tabLength = length, g.tabHeight = height;
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::setProgramKind(int index, GcodeSource::Kind kind)
{
    if (index < 0 || index >= gcode_.size() || gcode_[index].kind == kind)
        return;
    gcode_[index].kind = kind;
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::renamePlacementGroup(const QString &from, const QString &to)
{
    if (from.isEmpty() || to.isEmpty() || from == to)
        return;
    bool any = false;
    for (auto &s : gcode_)
        if (s.group == from)
            s.group = to, any = true;
    if (!any)
        return;
    setModified(true);
    emit gcodeChanged();
}

void ProjectModel::setPlacement(const QList<gcode::JobTransform> &own, const QHash<QString, gcode::JobTransform> &groups,
                                const calib::SectionPlan *plan)
{
    bool changed = false;
    for (int i = 0; i < gcode_.size(); ++i) {
        auto &g = gcode_[i];
        if (i < own.size() && !(g.transform == own[i]))
            g.transform = own[i], changed = true;
        if (!g.group.isEmpty() && groups.contains(g.group) && !(g.groupTransform == groups.value(g.group)))
            g.groupTransform = groups.value(g.group), changed = true;
    }
    if (!changed)
        return;
    if (plan)
        calib_.sections = *plan;
    setModified(true);
    if (plan)
        emit sectionsChanged();
    emit jobTransformChanged();
}

void ProjectModel::setProgramTransforms(const QList<gcode::JobTransform> &t, const calib::SectionPlan *plan)
{
    bool changed = false;
    for (int i = 0; i < gcode_.size() && i < t.size(); ++i)
        if (!(gcode_[i].transform == t[i])) {
            gcode_[i].transform = t[i];
            changed = true;
        }
    if (!changed)
        return;
    if (plan)
        calib_.sections = *plan;
    setModified(true);
    if (plan)
        emit sectionsChanged();
    emit jobTransformChanged();
}

board::BoardSetup ProjectModel::workBoard() const
{
    if (!isStandardMode())
        return board_;
    board::BoardSetup b;
    b.sides = board::Sides::Single;
    b.singleSidedCopper = board::CopperSide::Top;
    b.stockWidth = material_.width;
    b.stockHeight = material_.height;
    b.stockOrigin = geo::Point(0, 0);
    b.stockDefined = true;
    b.thickness = material_.thickness;
    b.copperThickness = 0;
    b.margin = 0;
    return b;
}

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
        if (op.spec.isPause())
            continue;
        if (op.status == OpStatus::Ready || op.status == OpStatus::Generating) {
            op.status = OpStatus::Stale;
            ++op.revision; // descarta cálculos en curso
            emit operationChanged(i);
        }
    }
}

OperationItem ProjectModel::makeItem(const cam::OperationSpec &s)
{
    OperationItem it;
    it.spec = s;
    if (it.spec.id.empty())
        it.spec.id = tools::newToolId();
    if (it.spec.isPause())
        it.status = OpStatus::Ready;   // no hay nada que generar
    return it;
}

int ProjectModel::addOperation(const cam::OperationSpec &spec)
{
    OperationItem it = makeItem(spec);
    const std::string id = it.spec.id;
    ops_.append(it);
    setModified(true);
    syncPauses(false);
    emit operationsChanged();
    return indexOfOperation(id);
}

cam::ToolUse ProjectModel::toolUse(int i) const
{
    if (i < 0 || i >= ops_.size())
        return {};
    const auto &o = ops_[i];
    return cam::toolUseOf(o.spec, o.result.get());
}

bool ProjectModel::syncPauses(bool emitStructure)
{
    if (!seq_.autoPauses)
        return false;
    std::vector<cam::OperationSpec> specs;
    std::vector<cam::ToolUse> uses;
    for (int i = 0; i < ops_.size(); ++i) {
        specs.push_back(ops_[i].spec);
        uses.push_back(toolUse(i));
    }
    const auto synced = cam::syncAutomaticPauses(specs, uses);
    bool structure = synced.size() != specs.size();
    for (size_t k = 0; !structure && k < synced.size(); ++k)
        structure = synced[k].id != specs[k].id;
    if (structure) {
        QList<OperationItem> next;
        for (const auto &s : synced) {
            const int old = indexOfOperation(s.id);
            if (old >= 0) {
                OperationItem it = ops_[old];
                it.spec = s;                      // las pausas pueden haber cambiado de texto
                next.append(it);
            } else {
                next.append(makeItem(s));
            }
        }
        ops_ = next;
        setModified(true);
        if (emitStructure)
            emit operationsChanged();
        return true;
    }
    // Misma estructura: actualizar textos de las pausas automáticas
    for (int k = 0; k < ops_.size(); ++k) {
        const auto &s = synced[static_cast<size_t>(k)];
        auto &cur = ops_[k].spec;
        if (s.isPause() && (s.pauseMessage != cur.pauseMessage || s.name != cur.name || s.pauseReason != cur.pauseReason
                            || s.side != cur.side)) {
            cur = s;
            emit operationChanged(k);
        }
    }
    return false;
}

void ProjectModel::setAutoPauses(bool on)
{
    if (seq_.autoPauses == on)
        return;
    seq_.autoPauses = on;
    if (!on) {
        // Las pausas existentes se conservan como manuales
        for (int i = 0; i < ops_.size(); ++i)
            if (ops_[i].spec.isPause() && ops_[i].spec.automatic) {
                ops_[i].spec.automatic = false;
                emit operationChanged(i);
            }
    } else {
        syncPauses();
    }
    setModified(true);
    emit sequenceSettingsChanged();
}

int ProjectModel::duplicateOperation(int i)
{
    if (i < 0 || i >= ops_.size())
        return -1;
    cam::OperationSpec s = ops_[i].spec;
    s.id = tools::newToolId();
    s.name += " (copia)";
    s.automatic = false;       // una pausa duplicada es manual
    const std::string id = s.id;
    ops_.insert(i + 1, makeItem(s));
    setModified(true);
    syncPauses(false);
    emit operationsChanged();
    return indexOfOperation(id);
}

void ProjectModel::removeOperation(int i)
{
    if (i < 0 || i >= ops_.size())
        return;
    ops_.removeAt(i);
    setModified(true);
    syncPauses(false);
    emit operationsChanged();
}

void ProjectModel::invalidateDependents(int from)
{
    // «Evitar pasadas innecesarias» usa lo que retiraron las operaciones anteriores
    for (int j = std::max(0, from); j < ops_.size(); ++j) {
        auto &op = ops_[j];
        if (!op.spec.skipCleared || op.spec.isPause() || op.status != OpStatus::Ready)
            continue;
        op.status = OpStatus::Stale;
        ++op.revision;
        emit operationChanged(j);
    }
}

void ProjectModel::moveOperation(int from, int to)
{
    if (from < 0 || from >= ops_.size() || to < 0 || to >= ops_.size() || from == to)
        return;
    ops_.move(from, to);
    invalidateDependents(std::min(from, to));
    setModified(true);
    syncPauses(false);
    emit operationsChanged();
}

void ProjectModel::setOperationSpec(int i, const cam::OperationSpec &spec)
{
    if (i < 0 || i >= ops_.size())
        return;
    auto &op = ops_[i];
    op.spec = spec;
    ++op.revision;
    if (op.spec.isPause()) {
        op.status = OpStatus::Ready;
        op.result.reset();
        op.graphics.reset();
    } else if (op.status != OpStatus::NotGenerated) {
        op.status = OpStatus::Stale;
    }
    setModified(true);
    emit operationChanged(i);
    invalidateDependents(i + 1);
    syncPauses();
}

void ProjectModel::setOperationEnabled(int i, bool enabled)
{
    if (i < 0 || i >= ops_.size() || ops_[i].spec.enabled == enabled)
        return;
    ops_[i].spec.enabled = enabled; // no invalida las trayectorias
    setModified(true);
    emit operationChanged(i);
    invalidateDependents(i + 1);
    syncPauses();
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
    const cam::ToolUse before = toolUse(i);
    ops_[i].result = std::move(r);
    ops_[i].graphics = std::move(g);
    ops_[i].status = OpStatus::Ready;
    emit operationChanged(i);
    // La perforación solo conoce sus brocas al generarse
    const cam::ToolUse after = toolUse(i);
    if (before.firstKey != after.firstKey || before.lastKey != after.lastKey || before.lastName != after.lastName)
        syncPauses();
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
                         const board::DesignPlacement &placement, const QList<cam::OperationSpec> &ops,
                         const SequenceSettings &settings, const calib::ProjectCalibration &calibration,
                         board::WorkMode mode, const board::WorkMaterial &material, const QList<GcodeSource> &gcode,
                         const gcode::JobTransform &jobTransform)
{
    gcode_ = gcode;
    jobTransform_ = jobTransform;
    // Programas sin colocación propia (llamadas antiguas): la común
    bool anyOwn = false;
    for (const auto &g : gcode_)
        anyOwn = anyOwn || !g.transform.identity();
    if (!anyOwn && !jobTransform.identity())
        for (auto &g : gcode_)
            g.transform = jobTransform;
    const bool modeChanged = mode != mode_;
    mode_ = mode;
    material_ = material;
    layers_ = layers;
    calib_ = calibration;
    calib_.allowSimulatedMaps = allowSimulatedMaps_;
    if (rehearsal_)
        realSides_[0] = calib_.sides[0], realSides_[1] = calib_.sides[1];   // lo real es lo que se abre
    board_ = b;
    placement_ = placement;
    seq_ = settings;
    ops_.clear();
    for (const auto &s : ops)
        ops_.append(makeItem(s));
    syncPauses(false);
    recomputePlacedBounds();
    emit layersReset();
    emit boardChanged();
    emit placementChanged();
    emit operationsChanged();
    emit sequenceSettingsChanged();
    emit calibrationChanged();
    emit materialChanged();
    emit gcodeChanged();
    emit jobTransformChanged();
    emit sectionsChanged();
    if (modeChanged)
        emit workModeChanged(mode_);
    setModified(false);
    emit documentReset();
}

ProjectSnapshot ProjectModel::snapshot() const
{
    return {layers_, board_, placement_, ops_, seq_, calib_, material_, gcode_, jobTransform()};
}

void ProjectModel::restore(const ProjectSnapshot &s)
{
    applySnapshot(s);
    setModified(true);
}

ProjectDocument ProjectModel::takeDocument() const
{
    return {snapshot(), mode_, filePath_, modified_};
}

void ProjectModel::loadDocument(const ProjectDocument &d)
{
    const bool modeChanged = d.mode != mode_;
    mode_ = d.mode;
    applySnapshot(d.snap);
    if (modeChanged)
        emit workModeChanged(mode_);
    setFilePath(d.filePath);
    emit documentReset();
    setModified(d.modified);
}

void ProjectModel::applySnapshot(const ProjectSnapshot &s)
{
    layers_ = s.layers;
    board_ = s.board;
    placement_ = s.placement;
    seq_ = s.seq;
    calib_ = s.calib;
    calib_.allowSimulatedMaps = allowSimulatedMaps_;
    material_ = s.material;
    gcode_ = s.gcode;
    jobTransform_ = s.jobTransform;
    ops_ = s.ops;
    revisionBase_ += 1'000'000;   // por encima de cualquier revisión anterior (incluidas las ediciones)
    quint64 k = 0;
    for (auto &op : ops_) {
        // Lo que se estuviera calculando ya no corresponde
        op.revision = revisionBase_ + ++k;
        if (op.status == OpStatus::Generating)
            op.status = op.result ? OpStatus::Stale : OpStatus::NotGenerated;
    }
    recomputePlacedBounds();
    emit layersReset();
    emit boardChanged();
    emit placementChanged();
    emit operationsChanged();
    emit sequenceSettingsChanged();
    emit calibrationChanged();
    emit materialChanged();
    emit gcodeChanged();
    emit jobTransformChanged();
    emit sectionsChanged();
}

void ProjectModel::setFiducials(const board::FiducialSet &f)
{
    calib_.fiducials = f;
    for (int i = 0; i < ops_.size(); ++i) {
        auto &op = ops_[i];
        if (op.spec.type == cam::OperationType::Fiducials
            && (op.status == OpStatus::Ready || op.status == OpStatus::Generating)) {
            op.status = OpStatus::Stale;
            ++op.revision;
            emit operationChanged(i);
        }
    }
    setModified(true);
    emit calibrationChanged();
}

void ProjectModel::defineFiducials(const board::FiducialSet &f)
{
    const auto &old = calib_.fiducials;
    bool moved = old.positions.size() != f.positions.size();
    for (size_t i = 0; !moved && i < f.positions.size(); ++i)
        moved = std::hypot(old.positions[i].x - f.positions[i].x, old.positions[i].y - f.positions[i].y) > 1e-6;
    if (moved)
        for (auto s : {board::MachiningSide::Top, board::MachiningSide::Bottom}) {
            calib_.side(s).fiducials.clear();
            calib_.side(s).fiducialFit = calib::RigidFit{};
        }
    setFiducials(f);
}

void ProjectModel::setSideCalibration(board::MachiningSide side, const calib::SideCalibration &c)
{
    calib_.side(side) = c;
    setModified(true);
    emit calibrationChanged();
}

void ProjectModel::setAllowSimulatedMaps(bool on)
{
    allowSimulatedMaps_ = on;
    if (calib_.allowSimulatedMaps == on)
        return;
    calib_.allowSimulatedMaps = on;
    emit calibrationChanged();
}

void ProjectModel::setCorrectionSettings(const calib::CorrectionSettings &st)
{
    calib_.settings = st;
    setModified(true);
    emit calibrationChanged();
}

} // namespace adza::app
