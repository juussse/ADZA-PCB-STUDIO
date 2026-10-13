// SPDX-License-Identifier: MIT
// Resultado de interpretar un archivo Gerber (RS-274X / X2).
#pragma once

#include "../Diagnostics.h"
#include "../geometry/Geometry.h"

#include <map>
#include <string>
#include <vector>

namespace adza::gerber {

enum class Units { Millimeters, Inches };
enum class ZeroOmission { Leading, Trailing, None };

/// Línea central de un trazo (D01) tal como aparece en el archivo, sin aplicar
/// polaridad. Útil para contornos de placa y trazos de ancho cero.
struct Stroke {
    geo::Path points;     ///< mm, Y hacia arriba
    double width = 0.0;   ///< ancho de la apertura (mm); 0 = apertura de tamaño cero
};

struct Statistics {
    int apertures = 0;
    int macros = 0;
    int flashes = 0;
    int linearDraws = 0;
    int arcDraws = 0;
    int regions = 0;
    int clearObjects = 0;
    int stepRepeatCopies = 0;
};

struct GerberLayer {
    std::string fileName;

    // --- Cabecera / atributos ---------------------------------------------
    Units sourceUnits = Units::Millimeters;
    bool formatSpecified = false;
    int xInteger = 0, xDecimal = 0, yInteger = 0, yDecimal = 0;
    ZeroOmission zeroOmission = ZeroOmission::Leading;
    bool incremental = false;

    std::string imageName;   ///< %IN (obsoleto, informativo)
    std::string layerName;   ///< %LN (informativo)
    /// Atributos de archivo X2 (%TF). Clave sin el punto inicial, p. ej.
    /// "FileFunction" → {"Copper","L1","Top"}.
    std::map<std::string, std::vector<std::string>> fileAttributes;

    // --- Geometría resuelta (mm, Y hacia arriba) ----------------------------
    /// Área oscura final tras aplicar la polaridad en orden (objetos claros
    /// solo borran lo dibujado antes que ellos).
    geo::Paths darkArea;
    /// Líneas centrales de todos los trazos.
    std::vector<Stroke> strokes;
    geo::BBox bounds;        ///< Caja de darkArea ∪ strokes

    Statistics stats;
    Diagnostics diagnostics;

    bool hasFileAttribute(const std::string &key) const { return fileAttributes.count(key) > 0; }
    /// Primer valor del atributo o cadena vacía.
    std::string fileAttribute(const std::string &key, size_t index = 0) const;
};

struct ParseOptions {
    /// Error de cuerda máximo al aproximar arcos y círculos (mm).
    double arcTolerance = geo::kDefaultArcTolerance;
};

/// Interpreta el contenido completo de un archivo Gerber. Nunca lanza
/// excepciones por datos mal formados: los problemas se registran en
/// `diagnostics` (con número de línea) y se continúa cuando es seguro.
GerberLayer parseGerber(const std::string &content, const std::string &fileName = {},
                        const ParseOptions &options = {});

/// Heurística rápida: ¿el texto parece Gerber?
bool looksLikeGerber(const std::string &content);

} // namespace adza::gerber
