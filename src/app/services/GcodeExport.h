// SPDX-License-Identifier: MIT
// Exportación de la secuencia de fabricación a G-code (GRBL 1.1).
#pragma once

#include "ProjectModel.h"

#include "cam/GrblPost.h"
#include "machine/MachineProfile.h"

#include <QString>
#include <QStringList>

namespace adza::app {

/// Genera el G-code de la secuencia del proyecto en su orden. Las operaciones
/// sin generar, desactualizadas o en cálculo producen un error (no se exporta
/// nada a medias). `programName` se usa en la cabecera y en los nombres.
cam::PostResult buildGcode(const ProjectModel &model, const machine::MachineProfile &machine,
                           const QString &programName, bool splitAtPauses);

/// Nombre de programa por defecto (el del proyecto, o «programa»).
QString defaultProgramName(const ProjectModel &model);

/// Escribe los archivos en `directory`. Devuelve las rutas escritas; si algo
/// falla, `error` explica qué (los archivos ya escritos se conservan).
QStringList writeGcodeFiles(const cam::PostResult &r, const QString &directory, QString *error = nullptr);

} // namespace adza::app
