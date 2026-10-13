// SPDX-License-Identifier: MIT
// Estado del proyecto abierto: capas importadas y su presentación.
#pragma once

#include "ImportService.h"

#include <QColor>
#include <QList>
#include <QObject>

namespace adza::app {

struct LayerItem {
    ImportedLayer source;
    layers::LayerFunction function = layers::LayerFunction::Unknown;  ///< asignada (auto o manual)
    bool functionAssignedManually = false;
    QColor color;
    double opacity = 0.75;
    bool visible = true;
};

/// Color por defecto de cada función de capa (vista sobre fondo oscuro).
QColor defaultColor(layers::LayerFunction f);
/// Orden de dibujo (mayor = encima).
int drawOrder(layers::LayerFunction f);

class ProjectModel : public QObject {
    Q_OBJECT
public:
    explicit ProjectModel(QObject *parent = nullptr) : QObject(parent) {}

    const QList<LayerItem> &layers() const { return layers_; }
    int count() const { return static_cast<int>(layers_.size()); }
    const LayerItem &at(int i) const { return layers_[i]; }

    void addLayers(const QList<ImportedLayer> &imported);
    void removeLayer(int index);
    void clear();

    void setVisible(int index, bool v);
    void setColor(int index, const QColor &c);
    void setOpacity(int index, double o);
    /// Asignación manual de la función (no cambia el color si el usuario lo
    /// personalizó).
    void setFunction(int index, layers::LayerFunction f);

    /// Caja que contiene todas las capas visibles (mm).
    QRectF visibleBounds() const;
    /// Caja de todas las capas.
    QRectF allBounds() const;

    /// Índices ordenados para dibujar (de abajo arriba).
    QList<int> drawingOrder() const;

signals:
    void layersReset();
    void layerChanged(int index);

private:
    QList<LayerItem> layers_;
};

} // namespace adza::app
