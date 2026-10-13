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
//   * cada pausa (operación «Pausa») apaga el husillo, sube a la altura de
//     cambio de herramienta y emite M0. Si la herramienta o la cara cambian y
//     no hay pausa, se añade una OBLIGATORIA (nunca se cambia de herramienta
//     con el programa en marcha);
//   * láser: M4 (potencia dinámica, requiere $32=1) y S0 en todos los
//     desplazamientos rápidos, de modo que el láser no queda encendido en los
//     G0 aunque el modo láser estuviera desactivado;
//   * comentarios en ASCII con la trazabilidad: paso, operación, cara,
//     herramienta y parámetros.
// GRBL no admite M6, ciclos fijos (G81–G83) ni compensación de radio: no se
// usan. Las pausas que requieren volver a fijar Z llevan el marcador
// «(ADZA:RECALIBRAR_Z)» para el asistente de Control CNC (Etapa G).
#pragma once

#include "Operation.h"

#include <string>
#include <vector>

namespace adza::cam {

struct PostOptions {
    std::string programName = "programa";
    std::string generatedAt;            ///< fecha y hora para la cabecera (vacío = no se escribe)
    std::string appVersion;
    /// Un archivo por tramo entre pausas, en lugar de un único archivo con M0.
    bool splitAtPauses = false;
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

struct GcodeFile {
    std::string name;                   ///< nombre de archivo sugerido (sin carpeta)
    std::string title;                  ///< p. ej. "Parte 2 de 3: pasos 4-6"
    std::string text;
    std::string beforeRunning;          ///< qué hacer antes de ejecutarlo (archivos por tramo)
    int firstStep = 0, lastStep = 0;
    double estimatedSeconds = 0;        ///< planificador con aceleraciones (sin las pausas)
    int pauses = 0;
    int lines = 0;
};

struct PostResult {
    std::vector<GcodeFile> files;
    Diagnostics diagnostics;
    int pauses = 0;                     ///< pausas emitidas (incluidas las obligatorias)
    int forcedPauses = 0;               ///< añadidas porque faltaban

    bool ok() const { return !hasErrors(diagnostics) && !files.empty(); }
};

PostResult postProcessGrbl(const std::vector<PostStep> &steps, const board::BoardSetup &board,
                           const machine::MachineProfile &machine, const PostOptions &opt);

} // namespace adza::cam
