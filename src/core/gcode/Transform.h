// SPDX-License-Identifier: MIT
// Transformación en el plano XY de un programa G-code (modo Sender estándar):
// desplazar, girar, espejar y escalar el trabajo para colocarlo sobre el material.
//
// Se reescribe el texto línea a línea (lineMap dice de qué línea original sale cada una):
//   * movimientos absolutos (G90): el punto destino se transforma; si la línea solo trae
//     X o Y, se completa con la posición en curso y se escriben las dos;
//   * movimientos incrementales (G91): el vector se gira, espeja y escala (sin desplazar);
//   * arcos G2/G3 en el plano XY: I/J (incrementales, G91.1) se tratan como vectores, R se
//     escala; con un número impar de espejos el sentido se invierte (G2 ↔ G3);
//   * Z, avances, husillo y comentarios no cambian.
// No se transforman (y se avisa): G53 (coordenadas de máquina), G28/G30, G10 y G92.
// Los arcos en los planos XZ/YZ (G18/G19), al girar, espejar o escalar, dejan de estar en un
// plano de GRBL: se escriben como tramos rectos G1 (desviación ≤ 0,002 mm, como $12). Esa
// línea se convierte en varias; el resto conserva su línea.
// Las cuentas se hacen en mm; con G20 se convierte al leer y al escribir.
#pragma once

#include "GcodeProgram.h"

#include <string>
#include <vector>

namespace adza::gcode {

/// Colocación del trabajo: p' = R·S·M·(p − pivote) + pivote + (dx, dy).
struct JobTransform {
    /// Alrededor de qué se gira, espeja y escala: X0 Y0 del propio programa (su esquina sigue
    /// en la del material si no se desplaza), el centro de lo que corta ese programa (gira en su
    /// sitio) o el centro de lo que cortan todos los programas juntos (el conjunto gira entero).
    enum class Pivot { ProgramOrigin, CutCenter, GroupCenter };
    Pivot pivot = Pivot::ProgramOrigin;
    double dx = 0, dy = 0;          ///< desplazamiento (mm)
    double rotationDeg = 0;         ///< giro antihorario (grados)
    double scale = 1.0;             ///< escala en X e Y (Z no cambia)
    bool mirrorX = false;           ///< espejo izquierda ↔ derecha
    bool mirrorY = false;           ///< espejo arriba ↔ abajo

    bool identity() const;   ///< sin efecto (el pivote da igual)
    bool operator==(const JobTransform &o) const;
    bool operator!=(const JobTransform &o) const { return !(*this == o); }
};

/// x' = a·x + b·y + e,  y' = c·x + d·y + f  (mm).
struct Affine2D {
    double a = 1, b = 0, c = 0, d = 1, e = 0, f = 0;
    double det() const { return a * d - b * c; }
    void apply(double x, double y, double &ox, double &oy) const;
    void applyVector(double x, double y, double &ox, double &oy) const;
};

/// Afín de la colocación, girando y espejando alrededor de (pivotX, pivotY).
Affine2D makeAffine(const JobTransform &t, double pivotX, double pivotY);

struct TransformResult {
    std::string text;
    Diagnostics diagnostics;        ///< errores = el programa no se pudo transformar bien (línea = la original)
    std::vector<int> lineMap;       ///< línea del resultado (índice + 1) → línea del original
};

TransformResult transformProgram(const std::string &text, const Affine2D &t);

/// Caja de los avances (lo que corta; sin los rápidos de ir y volver). false si no hay.
bool feedBounds(const Program &p, double &minX, double &minY, double &maxX, double &maxY);

} // namespace adza::gcode
