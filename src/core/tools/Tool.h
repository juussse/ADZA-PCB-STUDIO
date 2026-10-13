// SPDX-License-Identifier: MIT
// Herramientas de mecanizado y de grabado láser.
//
// Distinción importante (ver prompt maestro §6):
//   * diámetro nominal: el del vástago o el comercial (`diameter`);
//   * diámetro efectivo de corte: el ancho real que deja la herramienta a una
//     profundidad dada (effectiveWidthAt). En una fresa en V depende de la
//     profundidad; en una fresa recta y una broca es el nominal; en un láser
//     es el diámetro del punto (`tipDiameter`), sin profundidad mecánica.
#pragma once

#include "../Diagnostics.h"

#include <string>
#include <vector>

namespace adza::machine {
struct MachineProfile;
}

namespace adza::tools {

enum class ToolType {
    VBit,      ///< Fresa cónica en V (grabado / aislamiento)
    EndMill,   ///< Fresa recta (plana) — aislamiento, vaciado, contorneado
    Drill,     ///< Broca — perforación
    Laser,     ///< Módulo láser — grabado/ablación con un punto de diámetro dado
};

struct Tool {
    std::string id;               ///< identificador único y estable
    std::string name;
    ToolType type = ToolType::EndMill;

    // --- Geometría (mm, grados) ------------------------------------------
    double diameter = 1.0;        ///< nominal: vástago (V), corte (recta), broca; no aplica a láser
    double tipDiameter = 0.0;     ///< V: punta plana; láser: diámetro del punto
    double angleDeg = 30.0;       ///< V: ángulo incluido de la punta
    double fluteLength = 3.0;     ///< longitud útil de corte (no aplica a láser)

    // --- Parámetros de corte por defecto ---------------------------------
    double cutDepth = 0.1;        ///< profundidad total por defecto (mm, positiva)
    double stepDown = 0.1;        ///< profundidad por pasada (mm)
    double feedXY = 150.0;        ///< avance horizontal (mm/min)
    double feedZ = 50.0;          ///< avance de penetración (mm/min)
    double spindleRpm = 10000.0;  ///< husillo (RPM); no aplica a láser
    double laserPower = 0.0;      ///< láser: potencia en % (0–100) → S según $30
    int laserPasses = 1;          ///< láser: número de pasadas
    double overlap = 0.4;         ///< solapamiento entre pasadas paralelas (0–0.9)

    std::string notes;

    bool isMechanical() const { return type != ToolType::Laser; }

    /// Ancho de corte real a la profundidad `depth` (mm, positiva).
    double effectiveWidthAt(double depth) const;
    /// Profundidad necesaria para cortar un ancho dado (solo V). Devuelve -1
    /// si el ancho no es alcanzable (menor que la punta o mayor que el vástago).
    double depthForWidth(double width) const;
    /// Ancho de corte con los parámetros por defecto.
    double defaultWidth() const { return effectiveWidthAt(cutDepth); }
};

/// Valida la herramienta. Si se pasa la máquina, se comprueban también los
/// límites de avance y husillo.
Diagnostics validate(const Tool &t, const machine::MachineProfile *machine = nullptr);

/// Biblioteca inicial con herramientas típicas de PCB. Los avances y
/// velocidades son PUNTOS DE PARTIDA conservadores que deben ajustarse con
/// pruebas en la propia máquina y material.
std::vector<Tool> defaultToolLibrary();

const char *toolTypeName(ToolType t);
/// Genera un identificador nuevo (aleatorio, 16 hex).
std::string newToolId();

} // namespace adza::tools
