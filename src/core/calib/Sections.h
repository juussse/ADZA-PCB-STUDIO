// SPDX-License-Identifier: MIT
// Alineación por secciones (modo Sender estándar): una placa más grande que el recorrido de
// la máquina (p. ej. 45 × 28 cm en una de 30 × 20) se corta por partes, moviéndola entre una
// y otra.
//
//   * El programa se parte en TRAYECTORIAS: cada vez que la herramienta entra en el material
//     hasta que sale. Una trayectoria nunca se recorta: va entera en una sola sección.
//   * Cada SECCIÓN es un rectángulo de la placa (como mucho del tamaño del recorrido) que se
//     coloca dentro de la máquina; corta las trayectorias que caben enteras en él y que
//     ninguna sección anterior cortó (sin traslape).
//   * Tres FIDUCIALES (agujeros dentro de la placa) se miden con la sonda 3D en cada
//     colocación: el ajuste rígido (giro + desplazamiento, sin escala) lleva el programa de la
//     placa a la máquina. Tienen que quedar al alcance desde todas las secciones.
//   * Las trayectorias que pasarían por un fiducial lo destruirían: se apartan para la
//     última sección. Las que no caben en ninguna sección se señalan.
//
// Coordenadas: las de la placa (las del programa ya colocado en el material, X0 Y0 en su
// esquina inferior izquierda). Las de cada colocación, las de trabajo de la máquina.
#pragma once

#include "../Diagnostics.h"
#include "../gcode/GcodeProgram.h"
#include "../geometry/Geometry.h"
#include "Calibration.h"

#include <string>
#include <vector>

namespace adza::calib {

/// Una trayectoria de un programa: de la entrada en el material a la salida.
struct Trajectory {
    int id = 0;                 ///< índice global (todos los programas, en orden)
    int program = 0;            ///< programa al que pertenece
    int firstLine = 0, lastLine = 0;   ///< líneas del programa (1 = primera), incluidas
    size_t firstMove = 0, lastMove = 0;
    double toolDiameter = 3.175;
    geo::BBox bounds;           ///< lo que corta, ensanchado con el radio de la herramienta
    double startX = 0, startY = 0;
    double feed = 0, spindle = 0;
    int spindleDir = 0;
};

/// Herramienta por línea (la del programa; vacío = `defaultDiameter`).
struct ToolAt {
    int line = 1;
    double diameter = 3.175;
};

/// Parte un programa en trayectorias (ids desde `firstId`).
std::vector<Trajectory> splitTrajectories(const gcode::Program &p, int program, int firstId,
                                          const std::vector<ToolAt> &tools, double defaultDiameter = 3.175);

// Section y SectionPlan (los datos que se guardan en el proyecto) están en Calibration.h.

/// Reparto de las trayectorias entre las secciones.
struct SectionAssignment {
    std::vector<int> owner;             ///< por trayectoria: sección que la corta (−1 = ninguna)
    std::vector<int> unplaceable;       ///< no caben en ninguna sección (ni están hechas)
    std::vector<int> fiducialHazard;    ///< pasarían por un fiducial: van en la última sección
    int doneCount = 0;
    std::vector<int> perSection;        ///< cuántas corta cada sección
};

/// ¿La trayectoria pasa a menos del radio del fiducial + el de su herramienta + `margin`?
bool destroysFiducial(const Trajectory &t, const gcode::Program &p, const std::vector<geo::Point> &fiducials,
                      double fiducialDiameter, double margin = 0.5);

/// Reparte: cada trayectoria no hecha va a la primera sección que la contiene entera; las que
/// destruirían un fiducial, solo a la última sección. `hazard` = destroysFiducial por trayectoria.
SectionAssignment assignSections(const SectionPlan &plan, const std::vector<Trajectory> &all,
                                 const std::vector<char> &hazard);

/// Comprobaciones del plan contra el recorrido de la máquina ($130/$131): tamaño de la sección,
/// tres fiduciales dentro de la placa y no alineados, y al alcance desde cada sección (la
/// sección y los fiduciales caben a la vez en el recorrido) y desde la primera colocación (con
/// la esquina X0 Y0). Errores = no se puede cortar así.
Diagnostics checkSectionPlan(const SectionPlan &plan, double boardW, double boardH, double travelX, double travelY);

/// Colocación prevista de una sección antes de medirla: la placa movida para que la esquina
/// inferior izquierda de la sección quede en X0 Y0 de trabajo.
Rigid2D nominalPlacement(const Section &s);

/// Programa de una sección: las trayectorias `ids` del programa (en su orden), cada una
/// precedida de subir a `safeZ`, ir a su entrada y fijar su avance y husillo. Necesita un
/// programa en mm y absoluto (G21 G90). `lineTrajectory` da, por línea del resultado, la
/// trayectoria (o −1). Las coordenadas siguen siendo las de la placa: se llevan a la máquina
/// con transformProgram() y el ajuste de la sección.
struct SectionProgram {
    std::string text;
    std::vector<int> lineTrajectory;
    Diagnostics diagnostics;
};
SectionProgram sectionProgram(const std::string &text, const gcode::Program &p, const std::vector<Trajectory> &all,
                              const std::vector<int> &ids, double safeZ = 5.0);

/// Trayectorias hechas a partir de las líneas confirmadas por GRBL (`confirmed[i]` = línea i+1
/// del programa de la sección): una trayectoria está hecha si todas sus líneas lo están.
std::vector<int> trajectoriesConfirmed(const SectionProgram &sp, const std::vector<char> &confirmed);

/// Firma de los programas (para saber si `done` sigue valiendo).
std::string programsKey(const std::vector<std::string> &texts);

} // namespace adza::calib
