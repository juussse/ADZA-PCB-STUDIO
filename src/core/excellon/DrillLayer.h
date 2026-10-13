// SPDX-License-Identifier: MIT
// Resultado de interpretar un archivo de perforación Excellon (NC drill).
#pragma once

#include "../Diagnostics.h"
#include "../geometry/Geometry.h"

#include <map>
#include <string>
#include <vector>

namespace adza::excellon {

enum class Plating { Unknown, Plated, NonPlated, Mixed };

struct DrillTool {
    int number = 0;
    double diameter = 0.0;           ///< mm
    Plating plating = Plating::Unknown;
};

struct DrillHit {
    int tool = 0;
    geo::Point position;             ///< mm
};

/// Ranura u orificio fresado: trayectoria de la línea central.
struct DrillSlot {
    int tool = 0;
    geo::Path path;                  ///< mm
};

struct DrillLayer {
    std::string fileName;
    bool metric = true;              ///< unidades declaradas en el archivo
    bool unitsDeclared = false;
    int integerDigits = 0, decimalDigits = 0;
    bool leadingZerosKept = false;   ///< "LZ" (se omiten los ceros finales)

    std::map<int, DrillTool> tools;
    std::vector<DrillHit> hits;
    std::vector<DrillSlot> slotPaths;
    Plating filePlating = Plating::Unknown;   ///< según atributos del archivo

    geo::BBox bounds;                ///< incluye el radio de cada herramienta
    Diagnostics diagnostics;

    /// Geometría de los agujeros/ranuras como polígonos (para visualizar).
    geo::Paths toPolygons(double arcTolerance = geo::kDefaultArcTolerance) const;
};

DrillLayer parseExcellon(const std::string &content, const std::string &fileName = {});

/// Heurística rápida: ¿el texto parece Excellon?
bool looksLikeExcellon(const std::string &content);

} // namespace adza::excellon
