// SPDX-License-Identifier: MIT
// Órdenes de GRBL 1.1 para mover la máquina a mano y fijar el cero Z entre
// archivos (cambio de herramienta). Solo generan el texto; quien las envía
// es el enlace con la máquina (real en la Etapa G, o simulado).
#pragma once

#include "MachineProfile.h"

#include <string>
#include <vector>

namespace adza::machine::grbl {

/// Movimiento manual relativo ($J=). GRBL lo cancela con la orden de tiempo
/// real 0x85 y no altera el estado modal del programa.
std::string jog(double dx, double dy, double dz, double feed);

/// Ir a una altura absoluta del sistema de trabajo (manual, $J=).
std::string jogToZ(double z, double feed);
/// Ir a una posición X Y absoluta del sistema de trabajo (manual, $J=), sin mover Z.
std::string jogToXY(double x, double y, double feed);

/// Fija el cero X Y del sistema de trabajo G54 en la posición actual.
std::string setXYZero();
/// Cero de trabajo en los ejes indicados en la posición actual (G10 L20 P1 …0).
std::string setAxesZero(bool x, bool y, bool z);

/// Fija X Y del sistema de trabajo G54 de modo que la posición actual valga (x, y).
std::string setXYTo(double x, double y);

/// Fija Z del sistema de trabajo G54 de modo que la posición actual valga `z`.
std::string setZ(double z);

/// Secuencia para medir la superficie con la sonda de continuidad y fijar el
/// cero Z: búsqueda rápida hacia abajo (G38.2, recorrido máximo de la sonda),
/// retroceso, segunda aproximación lenta, Z = espesor de la placa de contacto
/// (0 si se toca el cobre directamente) y subida a `clearance` mm sobre la
/// superficie. Si no hay contacto en el recorrido, GRBL da ALARM:5 y se detiene.
std::vector<std::string> probeZ(const ProbeConfig &probe, double clearance);

/// Método del papel: la punta está tocando una hoja de `paperThickness` mm
/// colocada sobre el cobre → Z = espesor del papel.
std::vector<std::string> paperZero(double paperThickness, double clearance);

} // namespace adza::machine::grbl
