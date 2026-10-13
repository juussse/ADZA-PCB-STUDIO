// SPDX-License-Identifier: MIT
// Operaciones de MANUFACTURA (producen trayectorias). No confundir con las
// transformaciones del diseño (board/Placement.h), que solo cambian dónde
// queda el diseño sobre el material.
//
// Arquitectura extensible: cada tipo de operación es un OperationGenerator
// registrado en operationRegistry(); declara sus herramientas compatibles y
// genera un OperationResult. La validación común (herramienta, envolvente
// dentro del material, profundidades, estadísticas) la aplica
// generateOperation() a todas por igual.
#pragma once

#include "../Diagnostics.h"
#include "../board/BoardSetup.h"
#include "../board/Placement.h"
#include "../machine/MachineProfile.h"
#include "Toolpath.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

namespace adza::cam {

enum class OperationType {
    Isolation,     ///< Aislamiento de pistas: contornos alrededor del cobre
    Clearing,      ///< Vaciado: retira todo el cobre no deseado de una región
    Drilling,      ///< Perforación con brocas (y fresado de agujeros grandes/ranuras)
    Contour,       ///< Contorneado: separa la placa del material
    LaserExpose,   ///< Láser: retira la capa protectora (pintura/resina) donde
                   ///< el cobre debe corroerse después. No vaporiza el cobre.
};

enum class ContourSide { Outside, Inside };
enum class ClearBoundary { Outline, Stock };
enum class LaserMode {
    Fill,          ///< Expone toda la zona a corroer (relleno por líneas)
    Rings,         ///< Expone solo anillos alrededor del cobre (más rápido)
};

struct OperationSpec {
    std::string id;
    std::string name;
    OperationType type = OperationType::Isolation;
    bool enabled = true;
    board::MachiningSide side = board::MachiningSide::Bottom;

    tools::Tool tool;               ///< copia de la herramienta usada
    bool hasTool = false;           ///< Perforación: fresa opcional para agujeros grandes y ranuras

    double depth = 0;               ///< profundidad (positiva); 0 = la de la herramienta
    double overlap = 0.4;           ///< solapamiento entre pasadas (0–0.9)

    // Aislamiento
    int passes = 1;

    // Vaciado
    double clearance = 0.0;         ///< distancia extra que se respeta alrededor del cobre
    ClearBoundary boundary = ClearBoundary::Outline;

    // Perforación
    double drillTolerance = 0.05;   ///< diferencia admisible entre broca y agujero (mm)
    double breakthrough = 0.3;      ///< profundidad extra bajo la placa (mm)
    bool includePlated = true;
    bool includeNonPlated = true;

    // Contorneado
    ContourSide contourSide = ContourSide::Outside;
    int tabCount = 4;
    double tabWidth = 3.0;          ///< ancho de cada pestaña (mm)
    double tabHeight = 0.6;         ///< material que queda en la pestaña (mm)

    // Láser
    LaserMode laserMode = LaserMode::Fill;
    int laserRings = 3;
    double hatchAngleDeg = 0;
    bool laserInvert = false;       ///< exponer el cobre en lugar de lo que se corroe
};

struct Hole {
    geo::Point pos;                 ///< colocado
    double diameter = 0;
    int plating = 0;                ///< 0 desconocido, 1 metalizado, 2 no metalizado
};

struct Slot {
    geo::Path path;                 ///< línea central (colocado)
    double width = 0;
    int plating = 0;
};

/// Datos de entrada de las operaciones, ya en coordenadas «colocado».
struct CamContext {
    board::BoardSetup board;
    machine::MachineProfile machine;
    geo::Paths copperTop;           ///< cobre que debe quedar, cara superior
    geo::Paths copperBottom;        ///< cobre que debe quedar, cara inferior (vista desde arriba)
    geo::Paths outlineRegion;       ///< interior de la placa terminada
    bool hasOutline = false;
    std::vector<Hole> holes;
    std::vector<Slot> slotList;
    std::vector<tools::Tool> library;
    double arcTolerance = 0.005;

    const geo::Paths &copper(board::MachiningSide s) const
    {
        return s == board::MachiningSide::Top ? copperTop : copperBottom;
    }
    geo::Paths stockRegion() const;
};

struct OperationResult {
    std::vector<Toolpath> toolpaths;
    Diagnostics diagnostics;
    geo::Paths conflictRegions;     ///< donde la herramienta no cabe (cobre quedaría unido)
    geo::Paths residualRegions;     ///< material que no se retira (vaciado)
    geo::Paths outOfBounds;         ///< envolvente fuera del material
    ToolpathStats stats;

    bool ok() const { return !hasErrors(diagnostics); }
};

class OperationGenerator {
public:
    virtual ~OperationGenerator() = default;
    virtual OperationType type() const = 0;
    virtual const char *displayName() const = 0;
    virtual std::vector<tools::ToolType> compatibleTools() const = 0;
    /// ¿Necesita herramienta obligatoriamente?
    virtual bool requiresTool() const { return true; }
    virtual OperationResult generate(const OperationSpec &spec, const CamContext &ctx) const = 0;
};

const std::map<OperationType, std::unique_ptr<OperationGenerator>> &operationRegistry();
const OperationGenerator *generatorFor(OperationType t);

/// Genera y valida una operación (punto de entrada único).
OperationResult generateOperation(const OperationSpec &spec, const CamContext &ctx);

/// Especificación por defecto con una herramienta adecuada de la biblioteca.
OperationSpec defaultSpec(OperationType t, const std::vector<tools::Tool> &library, board::MachiningSide side);

/// Revisa la SECUENCIA de operaciones (se ejecutan en el orden de la lista).
/// Avisa de órdenes arriesgados: contorneado antes de otras operaciones de la
/// misma cara (la placa ya estaría suelta), operaciones de una cara
/// intercaladas con las de la otra (volteos innecesarios), etc.
Diagnostics checkSequence(const std::vector<OperationSpec> &ops);

const char *operationTypeName(OperationType t);
bool isCompatible(OperationType op, tools::ToolType tool);

} // namespace adza::cam
