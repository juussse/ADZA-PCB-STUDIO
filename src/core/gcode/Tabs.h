// SPDX-License-Identifier: MIT
// Lengüetas (puentes) en los contornos que atraviesan la placa: tramos en los que la fresa sube y
// deja material para que la pieza no se suelte antes de acabar (sobre todo en el corte por
// secciones, donde un contorno partido se termina en otra colocación).
//
//   * Se ponen en los recorridos de corte que bajan de la altura de la lengüeta (−espesor +
//     altura): en cada contorno, `count` repartidas por igual a lo largo de su primera vuelta,
//     solo en tramos rectos y lejos de las esquinas (si no caben, en el tramo recto más cercano).
//   * En todas las pasadas que bajan de esa altura (las de encima no cambian), la fresa sube a la
//     altura de la lengüeta durante su largo + el radio de la herramienta (lo que la fresa cubre).
//   * Sin lengüetas (o si ningún corte baja de esa altura) el programa queda idéntico.
//
// Solo programas en G90 y mm (los de Fusion). Coordenadas: las del programa (ya colocado).
#pragma once

#include "../Diagnostics.h"
#include "../geometry/Geometry.h"

#include <string>
#include <vector>

namespace adza::gcode {

struct TabOptions {
    int count = 4;              ///< por contorno
    double length = 5.0;        ///< largo de material que queda (mm)
    double height = 1.5;        ///< material que queda sobre el fondo de la placa (mm)
    double thickness = 18.0;    ///< espesor de la placa
    double toolDiameter = 3.0;  ///< la fresa (alarga el tramo en que sube)
};

struct TabResult {
    std::string text;                   ///< el programa con las lengüetas
    std::vector<geo::Point> tabs;       ///< centro de cada lengüeta
    int contours = 0;                   ///< contornos con lengüetas
    Diagnostics diagnostics;
};

TabResult addTabs(const std::string &text, const TabOptions &o);

} // namespace adza::gcode
