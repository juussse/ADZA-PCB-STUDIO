// SPDX-License-Identifier: MIT
// Cubo de orientación (como en los programas de CAD): se dibuja en una esquina
// de la vista 3D con la misma rotación que la cámara; un clic en una cara,
// arista o vértice coloca la cámara en esa vista.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera

#include <QRectF>

class QPainter;

namespace adza::app {

namespace viewcube {

/// Zona del cubo dentro de un widget de tamaño `size`: esquina superior derecha, como
/// en los programas de CAD (a la izquierda flota el navegador).
QRectF area(const QSizeF &size);
void paint(QPainter &p, const OrbitCamera &cam, const QRectF &area);
/// Si `pos` cae sobre el cubo, ajusta `yaw`/`pitch` a esa vista y devuelve true.
bool pick(const OrbitCamera &cam, const QRectF &area, const QPointF &pos, double &yaw, double &pitch);

} // namespace viewcube

} // namespace adza::app
