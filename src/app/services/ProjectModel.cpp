// SPDX-License-Identifier: MIT
#include "ProjectModel.h"

#include <algorithm>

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
    setModified(true);
    emit layersReset();
}

void ProjectModel::removeLayer(int index)
{
    if (index < 0 || index >= count())
        return;
    layers_.removeAt(index);
    setModified(true);
    emit layersReset();
}

void ProjectModel::clear()
{
    layers_.clear();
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
    const bool colorWasDefault = l.color == defaultColor(l.function);
    l.function = f;
    l.functionAssignedManually = f != l.source.detected.function;
    if (colorWasDefault)
        l.color = defaultColor(f);
    setModified(true);
    emit layerChanged(index);
}

QRectF ProjectModel::visibleBounds() const
{
    QRectF r;
    for (const auto &l : layers_)
        if (l.visible && l.source.bounds.isValid())
            r = r.isNull() ? l.source.bounds : r.united(l.source.bounds);
    return r;
}

QRectF ProjectModel::allBounds() const
{
    QRectF r;
    for (const auto &l : layers_)
        if (l.source.bounds.isValid())
            r = r.isNull() ? l.source.bounds : r.united(l.source.bounds);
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

void ProjectModel::setBoard(const board::BoardSetup &b)
{
    board_ = b;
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
    for (const auto &l : layers_)
        if (l.function == LayerFunction::BoardOutline && l.source.bounds.isValid()) {
            const QRectF b = l.source.centerlineBounds.isValid() ? l.source.centerlineBounds : l.source.bounds;
            r = r.isNull() ? b : r.united(b);
        }
    return r.isNull() ? allBounds() : r;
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

void ProjectModel::setModified(bool m)
{
    if (modified_ == m)
        return;
    modified_ = m;
    emit modifiedChanged(m);
}

void ProjectModel::reset(const QList<LayerItem> &layers, const board::BoardSetup &b)
{
    layers_ = layers;
    board_ = b;
    emit layersReset();
    emit boardChanged();
    setModified(false);
}

} // namespace adza::app
