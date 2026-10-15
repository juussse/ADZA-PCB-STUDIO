// SPDX-License-Identifier: MIT
// Agujeros fiduciales: 3 o 4 agujeros pasantes de referencia que se taladran
// en el material para volver a alinear el G-code con la placa real (al
// volver a montarla, al voltearla o entre operaciones).
//
// * Finos (≈0,8 mm): se alinean a ojo poniendo la herramienta encima.
//   Rápido pero impreciso (depende del operador).
// * Anchos (> 2 mm, típicamente 3–4 mm): la bola de la sonda 3D entra en el
//   agujero y toca su pared en 3 puntos; el centro se calcula.
#pragma once

#include "BoardSetup.h"

#include <vector>

namespace adza::board {

enum class FiducialKind { Fine, Wide };

struct FiducialSet {
    FiducialKind kind = FiducialKind::Wide;
    double diameter = 3.0;                 ///< mm
    std::vector<geo::Point> positions;     ///< centros en coordenadas «colocado» (3 o 4)

    bool empty() const { return positions.empty(); }
};

constexpr int kMinFiducials = 3;
constexpr int kMaxFiducials = 4;
constexpr double kWideFiducialMin = 2.2;   ///< diámetro mínimo de un fiducial ancho (mm)

/// Posiciones sugeridas: en las esquinas del material, a una distancia del
/// borde que deja pared alrededor del agujero. La disposición es siempre
/// asimétrica (con 3, sin la esquina superior derecha; con 4, la cuarta
/// desplazada hacia dentro): así un volteo equivocado se nota en el ajuste.
std::vector<geo::Point> suggestFiducials(const BoardSetup &b, int count, double diameter);

/// Diámetro por defecto de cada tipo.
double defaultFiducialDiameter(FiducialKind k);
const char *fiducialKindName(FiducialKind k);

} // namespace adza::board
