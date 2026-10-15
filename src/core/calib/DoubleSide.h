// SPDX-License-Identifier: MIT
// Etapa H: doble cara. Comprobaciones del volteo de la placa.
//
// Flujo: se fabrica la cara superior (con los fiduciales pasantes), se voltea
// la placa sobre el eje físico elegido (BoardSetup::flipAxis) dejándola en el
// mismo hueco, se miden los fiduciales desde la cara inferior y se alinea el
// G-code de esa cara con ellos.
//
// Un volteo sobre el otro eje equivale al volteo correcto más un giro de 180°
// de la placa: si el patrón de fiduciales no es simétrico a ese giro, el ajuste
// lo delata (los fiduciales medidos no casan con los previstos).
#pragma once

#include "../board/BoardSetup.h"
#include "../board/Fiducials.h"
#include "Calibration.h"

#include <string>
#include <vector>

namespace adza::calib {

/// Cómo voltear la placa (texto para el operador).
std::string flipInstructions(board::FlipAxis axis);
/// Nombre corto del eje («de izquierda a derecha», «de delante atrás»).
std::string flipAxisName(board::FlipAxis axis);

/// ¿El patrón de fiduciales coincide consigo mismo al girarlo 180° alrededor del
/// centro del material? Entonces un volteo sobre el eje equivocado no se detecta.
bool fiducialPatternSymmetric(const board::FiducialSet &f, const board::BoardSetup &b, double tolerance = 0.5);

struct FlipCheck {
    RigidFit fit;               ///< nominal (cara inferior, eje elegido) → medido
    RigidFit otherAxisFit;      ///< el mismo ajuste suponiendo el otro eje de volteo
    int measured = 0;
    bool wrongAxisSuspected = false;
    bool symmetricPattern = false;
    double offset = 0;          ///< desplazamiento del ajuste (mm)
    std::vector<Notice> notices;
    /// Se puede seguir con la cara inferior alineada (≥ 2 medidos y sin avisos críticos).
    bool ok() const;
};

/// Comprueba los fiduciales medidos en la cara inferior tras el volteo.
FlipCheck checkFlip(const board::FiducialSet &f, const board::BoardSetup &b, const std::vector<FiducialMeasurement> &bottom);

/// Avisos de planificación de un trabajo a doble cara.
struct DoubleSidePlan {
    bool doubleSided = false;
    bool hasTopWork = false, hasBottomWork = false;
    bool fiducialsDrilledFromTop = false;   ///< hay una operación de fiduciales en la cara superior
    bool fiducialsBeforeFlip = true;        ///< y va antes de la primera operación de la inferior
    int fiducialCount = 0;
    AlignMethod align = AlignMethod::None;
    bool shareAlignment = true;
};
std::vector<Notice> doubleSideNotices(const DoubleSidePlan &p, const board::FiducialSet &f, const board::BoardSetup &b);

} // namespace adza::calib
