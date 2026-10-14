// SPDX-License-Identifier: MIT
// Exportación de la secuencia de fabricación a G-code (GRBL 1.1).
#pragma once

#include "ProjectModel.h"

#include "cam/GrblPost.h"
#include "machine/MachineProfile.h"

#include <QString>
#include <QStringList>

namespace adza::app {

/// Genera el G-code de la secuencia del proyecto en su orden: un archivo por
/// tramo (se separa en cada pausa y en cada cambio de herramienta o de cara).
/// Las operaciones sin generar, desactualizadas o en cálculo producen un error
/// (no se exporta nada a medias). `programName` se usa en la cabecera y en los nombres.
cam::PostResult buildGcode(const ProjectModel &model, const machine::MachineProfile &machine,
                           const QString &programName);

/// Instrucciones del trabajo (orden de los archivos y qué hacer entre ellos).
QString jobReadme(const cam::PostResult &r, const QString &programName);

/// Nombre de programa por defecto (el del proyecto, o «programa»).
QString defaultProgramName(const ProjectModel &model);

/// Escribe los archivos y «<programa>_LEEME.txt» en `directory`. Devuelve las
/// rutas escritas; si algo falla, `error` explica qué (lo ya escrito se conserva).
QStringList writeGcodeFiles(const cam::PostResult &r, const QString &directory, const QString &programName,
                            QString *error = nullptr);

/// Escribe un ZIP con los archivos (separados) y el LEEME.txt.
bool writeGcodeZip(const cam::PostResult &r, const QString &zipPath, const QString &programName,
                   QString *error = nullptr);

} // namespace adza::app
