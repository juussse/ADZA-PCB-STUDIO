// SPDX-License-Identifier: MIT
// Iconos lineales minimalistas, dibujados con QPainter (sin archivos ni
// módulos extra). Cuadrícula de 24 × 24 y trazo de 1,8. Los de operación son de dos tonos:
// gris (texto) y el color de acento del tema.
//
// Nombres: play pause stop prev next send chev left right collapse expand
// plus folder machine board layers move eye file fit hand ruler grid cube rot
// flip center lock check up down trash copy cog home target probe unlock term
// pop x min grip follow code warn tool plug refresh sliders load export dots
// search iso drill contour laser clear pin edit bolt clock fiducial.
#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace adza::app::icons {

/// Icono del color indicado (por defecto, el del texto del tema actual).
QIcon icon(const QString &name, const QColor &color = QColor());
QPixmap pixmap(const QString &name, int size, const QColor &color = QColor());
/// ¿Existe un icono con ese nombre?
bool exists(const QString &name);

} // namespace adza::app::icons
