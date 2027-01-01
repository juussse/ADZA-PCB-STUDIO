// SPDX-License-Identifier: MIT
// Aplica la calibración al G-code final (texto de GrblPost):
//   * alineación: cada X Y nominal pasa por la transformación rígida medida
//     (fiduciales o bordes);
//   * mapa de alturas: a cada Z se le suma la altura del cobre en ese punto
//     (relativa al punto de referencia); los tramos de corte (G1) se trocean
//     para seguir la superficie.
// Solo admite lo que escribe el postprocesador: G0/G1 absolutos (G90), sin
// arcos ni G91; cualquier otra cosa da error y no se corrige nada.
#pragma once

#include "../Diagnostics.h"
#include "Calibration.h"

#include <string>
#include <vector>

namespace adza::calib {

struct Corrections {
    const HeightGrid *heightMap = nullptr;  ///< nulo = sin mapa
    bool align = false;
    Rigid2D rigid;
    double segmentLength = 1.0;
    std::string description;                ///< para la cabecera del archivo
    bool any() const { return heightMap || align; }
};

/// Correcciones activas y medidas para una cara (las no medidas no se aplican).
/// `laser`: archivo de láser; si su cara tiene la alineación propia del láser
/// medida, se usa esa en lugar de la general.
Corrections correctionsFor(const ProjectCalibration &pc, board::MachiningSide side, bool laser = false);

/// Correcciones de la sección `section` (corte por secciones): solo el mapa de alturas (la
/// alineación ya va en el ajuste de la sección). Vacío si el mapa está desactivado, no es válido,
/// se midió en otra colocación o con otro cero XY. `why`: el motivo (vacío si está desactivado).
Corrections sectionCorrections(const ProjectCalibration &pc, board::MachiningSide side, int section, double wcoX,
                               double wcoY, bool wcoKnown, std::string *why = nullptr);

struct CorrectedProgram {
    std::string text;
    Diagnostics diagnostics;
    double minDz = 0, maxDz = 0;            ///< corrección de Z aplicada
    int linesIn = 0, linesOut = 0;
    std::vector<int> lineMap;               ///< por línea del resultado: línea de la entrada (0 = cabecera)
    bool ok() const { return !hasErrors(diagnostics); }
};

CorrectedProgram applyCorrections(const std::string &gcode, const Corrections &c);

} // namespace adza::calib
