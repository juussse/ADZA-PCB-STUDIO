// SPDX-License-Identifier: MIT
// Representación gráfica de un resultado de operación (se construye en el
// hilo de cálculo y se comparte entre los visores).
#pragma once

#include "cam/Operation.h"

#include <QPainterPath>
#include <QPointF>
#include <QVector>

namespace adza::app {

struct ToolpathGraphics {
    QPainterPath cuts;         ///< líneas centrales de las cadenas de corte
    QPainterPath drills;       ///< círculos del diámetro de cada broca
    QVector<QPointF> drillCenters;
    QPainterPath conflicts;    ///< la herramienta no cabe
    QPainterPath residual;     ///< material que queda
    QPainterPath outOfBounds;  ///< envolvente fuera del material
    double toolWidth = 0;      ///< ancho de corte principal (para mostrar el barrido)
    QPointF firstPoint;        ///< inicio de la operación
    bool hasFirstPoint = false;
};

ToolpathGraphics buildGraphics(const cam::OperationResult &r);

} // namespace adza::app
