// SPDX-License-Identifier: MIT
// Exportación de la secuencia de fabricación a G-code (GRBL 1.1).
#pragma once

#include "ProjectModel.h"

#include "calib/Calibration.h"
#include "calib/Sections.h"
#include "cam/GrblPost.h"
#include "gcode/GcodeProgram.h"
#include "machine/MachineProfile.h"

#include <QString>
#include <QStringList>

#include <memory>
#include <vector>

namespace adza::app {

/// Trabajo del modo Sender estándar: los programas G-code importados, preparados para
/// GRBL (M6 convertidos en pausas) y comprobados contra GRBL, el material y la máquina.
struct StandardJob {
    cam::PostResult job;            ///< un archivo por programa; avisos de todos (con el nombre delante)
    std::vector<std::shared_ptr<const gcode::Program>> programs;   ///< uno por archivo
    std::vector<Diagnostics> fileDiagnostics;   ///< avisos de cada archivo (línea = la del archivo)
    std::vector<int> toolChanges;   ///< cambios de herramienta (M6) convertidos en cada archivo
    bool transformed = false;       ///< se aplicó la colocación del proyecto (desplazar, girar…)
    double pivotX = 0, pivotY = 0;  ///< centro del giro del primer programa
    std::vector<geo::Point> pivots; ///< centro del giro de cada programa (X0 Y0, su centro o el del conjunto)
    std::vector<std::vector<geo::Point>> tabs;   ///< lengüetas de cada programa (ya colocadas)
};

/// Prepara el trabajo del modo estándar a partir de los programas del proyecto. Lo que GRBL
/// rechazaría es un error (no se puede enviar); lo demás, advertencias que no impiden enviar.
StandardJob buildStandardJob(const ProjectModel &model, const machine::MachineProfile &machine);

/// Corte por secciones (modo estándar) visto sobre el trabajo actual: trayectorias de los
/// programas ya colocados, su reparto entre las secciones y las comprobaciones del plan.
struct SectionsView {
    std::vector<calib::Trajectory> trajectories;   ///< de todos los programas (ids globales)
    std::vector<int> programFirstId;               ///< id de la primera trayectoria de cada programa
    std::vector<const gcode::Program *> programs;  ///< el de cada trayectoria (los del trabajo)
    calib::SectionAssignment assignment;           ///< trozos y su reparto
    Diagnostics planDiagnostics;                   ///< checkSectionPlan y el estado de lo hecho (no bloquean)
    std::string programKey;                        ///< firma de programas + secciones + fiduciales (sectionsKey)
    bool doneValid = true;                         ///< `done` del plan corresponde a estos trozos
    /// Por programa y movimiento: 0 normal, 1 hecho, 2 fuera de todas las secciones,
    /// 3 de la sección elegida, 4 apartado por un fiducial (última sección). Un movimiento que
    /// se reparte entre trozos toma el estado que más importa (2, 3, 4, 0, 1).
    std::vector<std::vector<char>> moveState;
};
SectionsView sectionsView(const ProjectModel &model, const StandardJob &job, const machine::MachineProfile &machine,
                          int selectedSection, bool ignoreDone = false);
/// Ids de los trozos que corta la sección `k`, en el orden de corte (los apartados por un
/// fiducial, al final).
std::vector<int> sectionTrajectoryIds(const SectionsView &v, int k);

/// Límites del planificador (simulación y tiempos) a partir del perfil de la máquina.
gcode::MotionLimits motionLimits(const machine::MachineProfile &m);

/// Genera el G-code de la secuencia del proyecto en su orden: un archivo por
/// tramo (se separa en cada pausa y en cada cambio de herramienta o de cara).
/// En modo Sender estándar devuelve los programas importados (buildStandardJob).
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
