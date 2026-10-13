// SPDX-License-Identifier: MIT
// Transformaciones del DISEÑO (no son operaciones de manufactura).
//
// Cadena de coordenadas:
//
//   archivo (Gerber/Excellon)
//      │  DesignPlacement: rotación alrededor de un pivote + desplazamiento.
//      ▼  Lo decide el usuario al empezar la placa.
//   colocado (= coordenadas del visor y del material, vista superior)
//      │  machiningTransform(cara): espejo de la cara inferior según el eje
//      ▼  físico de volteo + traslación al origen del material.
//   trabajo (WCS de la cara que se mecaniza: X0 Y0 en la esquina del material)
//      │  Registro (Etapa F): rígido, a partir de mediciones con la sonda.
//      ▼  Alinea el G-code con la placa real y con las operaciones anteriores.
//   máquina
//
// Una vez mecanizada la primera operación, la colocación debe bloquearse: a
// partir de ahí cualquier corrección se hace por registro, no moviendo el diseño.
#pragma once

#include "../geometry/Geometry.h"
#include "BoardSetup.h"

namespace adza::board {

struct DesignPlacement {
    double rotationDeg = 0.0;   ///< antihorario, alrededor de `pivot`
    geo::Point pivot{0, 0};     ///< en coordenadas del archivo
    bool pivotSet = false;
    double offsetX = 0.0;       ///< desplazamiento tras la rotación (mm)
    double offsetY = 0.0;
    bool locked = false;        ///< no modificable (placa ya empezada)

    bool isIdentity() const { return rotationDeg == 0.0 && offsetX == 0.0 && offsetY == 0.0; }
    /// archivo → colocado
    geo::Transform2D transform() const;
};

/// Cara que se mecaniza.
enum class MachiningSide { Top, Bottom };

/// colocado → trabajo de la cara indicada. Para la cara inferior la placa se
/// voltea físicamente: el diseño se refleja respecto a la línea media del
/// material según el eje de volteo, de modo que el material ocupa el mismo
/// rectángulo y su esquina inferior izquierda vuelve a ser X0 Y0.
geo::Transform2D machiningTransform(const BoardSetup &b, MachiningSide side);

} // namespace adza::board
