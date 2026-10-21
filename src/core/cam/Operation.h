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
#include "../board/Fiducials.h"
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
    WorkAreaCut,   ///< Corte del área de trabajo: recorta el material bruto (rectángulo
                   ///< de la pestaña Proyecto, esquinas redondeables) de una placa mayor
    LaserExpose,   ///< Láser: retira la capa protectora (pintura/resina) donde
                   ///< el cobre debe corroerse después. No vaporiza el cobre.
    Pause,         ///< Pausa del programa (M0): cambio de herramienta, volteo,
                   ///< inspección… No produce trayectorias.
    Fiducials,     ///< Agujeros fiduciales (3 o 4) para alinear la placa real
                   ///< (Calibración). Pasantes: sirven para las dos caras.
    LaserRefHole,  ///< Agujero pasante muy pequeño para fijar el origen X0 Y0 del
                   ///< láser: se centra el haz en él y se asigna su coordenada.
};

/// Motivo de una pausa.
enum class PauseReason {
    Manual,        ///< añadida por el usuario
    ToolChange,    ///< cambio de herramienta entre operaciones
    SideChange,    ///< cambio de cara (voltear la placa)
};

enum class ContourSide { Outside, Inside };
enum class ClearBoundary { Outline, Stock };
enum class LaserMode {
    Fill,          ///< Expone toda la zona a corroer (relleno por líneas)
    Rings,         ///< Expone solo anillos alrededor del cobre (más rápido)
};
/// Para qué se usa el láser (en los dos casos solo retira una capa, no el cobre).
enum class LaserPurpose {
    EtchResist,    ///< Retira la capa protectora (pintura/resina) donde el cobre se corroerá
    SolderMask,    ///< Retira la máscara antisoldante ya curada sobre los pads (aberturas
                   ///< de la capa de máscara del diseño) para poder soldar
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
    /// Altura a la que sube la herramienta para ir de un tramo a otro (mm sobre
    /// la superficie). 0 = la «altura segura» del perfil de máquina.
    double travelZ = 0;
    /// Aislamiento y vaciado: une tramos seguidos sin subir cuando el camino entre
    /// ellos va por material que la operación retira de todos modos.
    bool linkPaths = true;
    /// Aislamiento y vaciado: no pasa por donde las operaciones anteriores (de fresa, de la misma
    /// cara) ya retiraron el cobre. Sirve para dar primero una pasada con una fresa gruesa y después
    /// otra con una fina que solo recorre lo que la gruesa no pudo despejar.
    bool skipCleared = false;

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

    // Corte del área de trabajo (usa también pestañas y exceso)
    double cornerRadius = 0.0;      ///< radio de las esquinas del área de trabajo (mm; 0 = vivas)

    // Láser
    LaserPurpose laserPurpose = LaserPurpose::EtchResist;
    /// Máscara antisoldante: crecimiento (+) o reducción (−) de las aberturas del diseño (mm).
    double maskExpansion = 0.0;
    LaserMode laserMode = LaserMode::Fill;
    int laserRings = 3;
    double hatchAngleDeg = 0;
    bool laserInvert = false;       ///< exponer el cobre en lugar de lo que se corroe

    // Agujero de referencia del láser: posición desde la esquina inferior izquierda
    // del material (mm). Lo taladra la herramienta de la operación (broca fina).
    double refHoleX = 3.0, refHoleY = 3.0;

    // Pausa
    std::string pauseMessage;       ///< texto para el operador
    PauseReason pauseReason = PauseReason::Manual;
    /// Pausa insertada automáticamente en un cambio de herramienta o de cara.
    /// Se elimina sola si deja de haber cambio; desmarcarla la convierte en manual.
    bool automatic = false;
    /// Tras la pausa hay que volver a fijar el cero Z (herramienta nueva). El
    /// G-code lo marca con un comentario «ADZA:RECALIBRAR_Z»; el asistente de
    /// Control CNC (Etapa G) lo hará con la sonda. GRBL no permite mover los
    /// ejes durante un M0, por lo que con otros emisores conviene exportar un
    /// archivo por tramo.
    bool recalibrateZ = false;

    bool isPause() const { return type == OperationType::Pause; }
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

struct OperationResult;

/// Operación anterior de la secuencia (para «Evitar pasadas innecesarias»): su especificación y,
/// si está al día, su resultado (si no, se vuelve a calcular).
struct PriorOperation {
    OperationSpec spec;
    std::shared_ptr<const OperationResult> result;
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
    board::FiducialSet fiducials;   ///< agujeros de referencia (colocado)
    geo::Paths maskTop, maskBottom; ///< aberturas de la máscara antisoldante (colocado; vacío = sin capa)
    double arcTolerance = 0.005;
    /// Operaciones anteriores de la secuencia, en orden (solo las necesita «skipCleared»).
    std::vector<PriorOperation> prior;

    const geo::Paths &copper(board::MachiningSide s) const
    {
        return s == board::MachiningSide::Top ? copperTop : copperBottom;
    }
    const geo::Paths &mask(board::MachiningSide s) const
    {
        return s == board::MachiningSide::Top ? maskTop : maskBottom;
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
const char *pauseReasonName(PauseReason r);
const char *laserPurposeName(LaserPurpose p);
/// Posición del agujero de referencia del láser (coordenadas «colocado»).
geo::Point laserRefHolePosition(const OperationSpec &s, const board::BoardSetup &b);

// ---------------------------------------------------------------------------
// Pausas automáticas
// ---------------------------------------------------------------------------
/// Herramientas con las que empieza y termina una operación. La clave es el
/// identificador de la herramienta; vacía = desconocida (p. ej. una
/// perforación sin generar: las brocas se eligen al generar), y una clave
/// desconocida se considera siempre distinta (lado seguro: se pone la pausa).
struct ToolUse {
    std::string firstKey, lastKey;
    std::string firstName, lastName;
};

/// Herramientas de una operación, a partir de su resultado si existe
/// (perforación con varias brocas) o de la especificación.
ToolUse toolUseOf(const OperationSpec &spec, const OperationResult *result);

/// Devuelve la secuencia con las pausas automáticas al día: una antes de cada
/// operación activa cuya herramienta (o cara) difiere de la de la operación
/// activa anterior, salvo que ya haya una pausa manual activa entre ambas. Las
/// pausas automáticas que dejan de ser necesarias se quitan; las que siguen
/// siéndolo conservan su identificador, si están activadas y la opción de
/// recalibrar Z (el texto se actualiza; editarlo la convierte en manual).
/// `uses[i]` corresponde a `ops[i]`.
std::vector<OperationSpec> syncAutomaticPauses(const std::vector<OperationSpec> &ops,
                                               const std::vector<ToolUse> &uses, bool includeSideChanges = true);

} // namespace adza::cam
