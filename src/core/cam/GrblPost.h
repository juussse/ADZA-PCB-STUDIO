// SPDX-License-Identifier: MIT
// Postprocesador de G-code para GRBL 1.1.
//
// Recorre la secuencia de fabricación EN SU ORDEN y escribe el programa:
//   * cada trayectoria pasa de coordenadas «colocado» a las de trabajo de su
//     cara (board::machiningTransform: espejo de la cara inferior y origen en
//     la esquina inferior izquierda del material);
//   * Z0 = superficie del cobre de la cara mecanizada; láser: Z0 = foco;
//   * entre cadenas la herramienta sube a la altura segura; bajada rápida solo
//     hasta `plungeClearance` y penetración al avance Z;
//   * el programa se DIVIDE EN ARCHIVOS en cada pausa (operación «Pausa») y en
//     cada cambio de herramienta o de cara, aunque falte la pausa (nunca se
//     cambia de herramienta con un programa en marcha). Los archivos no
//     contienen M0: entre uno y otro la aplicación pregunta al usuario y le
//     deja mover los ejes y volver a fijar Z;
//   * láser: M4 (potencia dinámica, requiere $32=1) y S0 en todos los
//     desplazamientos rápidos, de modo que el láser no queda encendido en los
//     G0 aunque el modo láser estuviera desactivado;
//   * comentarios en ASCII con la trazabilidad: paso, operación, cara,
//     herramienta y parámetros.
// GRBL no admite M6, ciclos fijos (G81–G83) ni compensación de radio: no se
// usan.
#pragma once

#include "Operation.h"

#include <string>
#include <vector>

namespace adza::cam {

struct PostOptions {
    std::string programName = "programa";
    std::string generatedAt;            ///< fecha y hora para la cabecera (vacío = no se escribe)
    std::string appVersion;
    double plungeClearance = 0.5;       ///< mm sobre la superficie: bajada rápida hasta aquí
    int decimals = 4;
    bool returnToOrigin = true;         ///< al terminar, ir a X0 Y0 a la altura de cambio
};

/// Un elemento de la secuencia: operación con su resultado, o pausa.
struct PostStep {
    const OperationSpec *spec = nullptr;
    const OperationResult *result = nullptr;   ///< nulo en las pausas
    int stepNumber = 0;                        ///< número de paso visible (1 = primero)
};

/// Un archivo del trabajo. Se ejecutan en orden; antes de cada uno (salvo el
/// primero, si no empieza con pausa) hay un cambio de herramienta, un volteo
/// o una pausa manual.
struct GcodeFile {
    std::string name;                   ///< nombre de archivo sugerido (sin carpeta)
    std::string title;                  ///< p. ej. "Archivo 2 de 3: pasos 4-6"
    std::string text;
    int index = 0, count = 1;           ///< posición en el trabajo
    std::string firstTool;              ///< herramienta que hay que montar
    tools::Tool tool;                   ///< esa herramienta (para dibujarla en la simulación)
    bool hasTool = false;
    /// G-code externo con varias herramientas: (línea desde la que vale, herramienta).
    std::vector<std::pair<int, tools::Tool>> toolsByLine;
    OperationType operation = OperationType::Isolation;   ///< tipo de la primera operación del archivo
    bool hasOperation = false;
    board::MachiningSide side = board::MachiningSide::Top;   ///< cara que se mecaniza
    std::string pauseTitle;             ///< motivo de la pausa anterior (vacío si no hay)
    std::string beforeRunning;          ///< qué hacer antes de ejecutarlo
    bool toolChange = false;            ///< antes hay un cambio de herramienta
    bool sideChange = false;            ///< antes hay que voltear la placa
    bool recalibrateZ = false;          ///< hay que volver a fijar el cero Z antes
    int firstStep = 0, lastStep = 0;
    double estimatedSeconds = 0;        ///< planificador con aceleraciones
    int lines = 0;
};

struct PostResult {
    std::vector<GcodeFile> files;
    Diagnostics diagnostics;
    int pauses = 0;                     ///< pausas entre archivos (incluidas las obligatorias)
    int forcedPauses = 0;               ///< cambios sin pausa en la secuencia (se separan igual)

    bool ok() const { return !hasErrors(diagnostics) && !files.empty(); }
};

PostResult postProcessGrbl(const std::vector<PostStep> &steps, const board::BoardSetup &board,
                           const machine::MachineProfile &machine, const PostOptions &opt);

} // namespace adza::cam
