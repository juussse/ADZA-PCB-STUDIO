// SPDX-License-Identifier: MIT
// Identificación de la función de una capa de fabricación.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace adza::layers {

enum class LayerFunction {
    Unknown,
    TopCopper,
    BottomCopper,
    InnerCopper,
    TopSolderMask,
    BottomSolderMask,
    TopSilkscreen,
    BottomSilkscreen,
    TopPaste,
    BottomPaste,
    BoardOutline,
    Drill,            ///< Taladros sin información de metalizado
    DrillPlated,
    DrillNonPlated,
    Other,            ///< Capa auxiliar conocida pero sin uso CAM (planos de taladro, mecánicas…)
};

enum class Side { None, Top, Bottom, Inner };
enum class Confidence { None, Low, Medium, High };
enum class SourceKind { Gerber, Excellon };

struct Classification {
    LayerFunction function = LayerFunction::Unknown;
    Confidence confidence = Confidence::None;
    std::string reason;   ///< Explicación en español de por qué se eligió
};

struct ClassifierInput {
    std::string fileName;       ///< nombre del archivo (puede incluir ruta dentro del ZIP)
    SourceKind kind = SourceKind::Gerber;
    /// Atributos X2 %TF (clave sin punto inicial), si los hay.
    std::map<std::string, std::vector<std::string>> fileAttributes;
    std::string imageName;      ///< %IN / %LN (obsoletos)
    /// Excellon: metalizado detectado en el contenido (Unknown/Plated/NonPlated).
    int drillPlatingHint = 0;   ///< 0 = desconocido, 1 = metalizado, 2 = no metalizado
};

Classification classify(const ClassifierInput &in);

const char *displayName(LayerFunction f);   ///< nombre en español
std::vector<LayerFunction> allFunctions();
Side sideOf(LayerFunction f);
bool isCopper(LayerFunction f);
bool isDrill(LayerFunction f);
const char *confidenceName(Confidence c);

} // namespace adza::layers
