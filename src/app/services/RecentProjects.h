// SPDX-License-Identifier: MIT
// Proyectos recientes (rediseño v0.14: página de inicio). Lista en QSettings
// (`proyectos/recientes`, del más reciente al más antiguo, hasta kMax) y una miniatura
// PNG por proyecto en la carpeta de datos (`miniaturas`), guardada al guardar el proyecto.
#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

namespace adza::app::recent {

constexpr int kMax = 12;

/// Rutas recientes (las que ya no existen se omiten).
QStringList list();
/// Pone `path` el primero (sin repetir).
void add(const QString &path);
void remove(const QString &path);
void clear();

/// Carpeta de las miniaturas y miniatura de un proyecto (vacía si no tiene).
QString thumbnailPath(const QString &projectPath);
void saveThumbnail(const QString &projectPath, const QImage &img);
QImage thumbnail(const QString &projectPath);

} // namespace adza::app::recent
