// SPDX-License-Identifier: MIT
// Configuración física de la placa y del material.
//
// Sistemas de coordenadas (prompt maestro §5):
//   * Diseño: coordenadas de los Gerber/Excellon (mm, Y hacia arriba).
//   * Material bruto: rectángulo de cobre virgen, ubicado en coordenadas de
//     diseño mediante `stockOrigin` (su esquina inferior izquierda).
//   * Trabajo (WCS): origen en la esquina inferior izquierda del material,
//     Z = 0 en la superficie superior del cobre de la cara que se mecaniza.
//     designToWork() convierte de diseño a trabajo para la cara superior.
//   * La cara inferior y el volteo se resolverán en la Etapa H con un eje de
//     volteo físico explícito; aquí solo se guarda la elección.
#pragma once

#include "../Diagnostics.h"
#include "../geometry/Geometry.h"

namespace adza::machine {
struct MachineProfile;
}

namespace adza::board {

enum class Sides { Single, Double };
enum class CopperSide { Top, Bottom };
enum class FlipAxis { AroundY, AroundX };   ///< eje físico de volteo (doble cara)

struct BoardSetup {
    Sides sides = Sides::Single;
    /// Cara de cobre que se fabrica en una placa de una cara. Para diseños de
    /// componentes pasantes suele ser la inferior.
    CopperSide singleSidedCopper = CopperSide::Bottom;
    FlipAxis flipAxis = FlipAxis::AroundY;

    double thickness = 1.6;        ///< espesor total del laminado (mm)
    double copperThickness = 0.035;///< espesor del cobre (mm; 35 µm = 1 oz)

    // Material bruto
    double stockWidth = 100.0;     ///< X (mm)
    double stockHeight = 70.0;     ///< Y (mm)
    geo::Point stockOrigin{0, 0};  ///< esquina inferior izquierda en coordenadas de diseño
    double margin = 5.0;           ///< margen entre el diseño y el borde del material (mm)

    bool stockDefined = false;     ///< false hasta que el usuario o «Ajustar» lo definan

    geo::BBox stockRect() const;
    /// Coloca el material alrededor del diseño con el margen indicado.
    void fitStockTo(const geo::BBox &design);
    /// Diseño → trabajo (cara superior): traslación al origen del material.
    geo::Transform2D designToWork() const;
};

/// Comprueba la coherencia de la placa frente al diseño y la máquina.
/// `design` = caja del contorno (o de todas las capas si no hay contorno).
Diagnostics validate(const BoardSetup &b, const geo::BBox &design, const machine::MachineProfile *machine);

const char *sidesName(Sides s);
const char *copperSideName(CopperSide s);

} // namespace adza::board
