// SPDX-License-Identifier: MIT
// Exportación de la secuencia de fabricación a G-code (GRBL 1.1).
#pragma once

#include "ProjectModel.h"

#include "calib/Calibration.h"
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

/// Zona de corte de cada archivo (para comprobar que el mapa de alturas la cubre).
std::vector<calib::JobArea> jobAreas(const cam::PostResult &r);

/// Avisos de calibración del trabajo (mapa de alturas desactivado = crítico…).
std::vector<calib::Notice> calibrationNotices(const cam::PostResult &r, const ProjectModel &model);

/// Aplica a cada archivo las correcciones activas y medidas de su cara
/// (pestaña CNC). Devuelve cuántos archivos se corrigieron; los errores van a
/// r.diagnostics. Los archivos corregidos llevan una cabecera que lo indica.
int applyCalibration(cam::PostResult &r, const ProjectModel &model);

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
