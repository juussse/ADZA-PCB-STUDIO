// SPDX-License-Identifier: MIT
#include "Fiducials.h"

#include <algorithm>

namespace adza::board {

std::vector<geo::Point> suggestFiducials(const BoardSetup &b, int count, double diameter)
{
    count = std::clamp(count, kMinFiducials, kMaxFiducials);
    const geo::BBox s = b.stockRect();
    // Pared de al menos 1,5 mm entre el agujero y el borde del material
    const double inset = std::max(2.5, diameter / 2 + 1.5);
    const double x0 = s.minX + inset, x1 = s.maxX - inset, y0 = s.minY + inset, y1 = s.maxY - inset;
    std::vector<geo::Point> p = {{x0, y0}, {x1, y0}, {x0, y1}};
    if (count == 4) {
        // El cuarto, desplazado hacia dentro: el conjunto no queda simétrico al girarlo
        // 180°, así que un volteo sobre el eje equivocado se detecta (doble cara).
        const double shift = std::clamp((x1 - x0) * 0.25, 4.0, 12.0);
        p.push_back({x1 - shift > x0 + 2 * diameter ? x1 - shift : x1, y1});
    }
    return p;
}

double defaultFiducialDiameter(FiducialKind k)
{
    return k == FiducialKind::Fine ? 0.8 : 3.0;
}

const char *fiducialKindName(FiducialKind k)
{
    return k == FiducialKind::Fine ? "Finos (alineación a ojo)" : "Anchos (sonda 3D, 3 puntos)";
}

} // namespace adza::board
