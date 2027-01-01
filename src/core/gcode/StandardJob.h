// SPDX-License-Identifier: MIT
// G-code externo del modo Sender estándar (Fusion y programas similares).
//
// La validación de GRBL 1.1 la hace parseProgram(): lo que GRBL rechazaría (G43,
// ciclos fijos, palabras no admitidas, F sin definir, arcos imposibles…) es un
// ERROR y bloquea el envío. Aquí se añade lo propio del modo estándar:
//   * rewriteToolChanges(): M6 (cambio de herramienta, que GRBL no tiene) pasa a ser
//     una pausa M0 con el husillo parado, en la misma línea; es una ADVERTENCIA.
//   * checkAgainstStock(): ADVERTENCIAS (se puede enviar igual) cuando el programa corta
//     fuera del material, lo atraviesa, va en rápido por dentro, avanza con el husillo
//     parado, supera los avances o la velocidad máximos o no cabe en la máquina.
// Coordenadas: las del programa = las de trabajo (X0 Y0 en la esquina inferior
// izquierda del material, Z = 0 en su superficie).
#pragma once

#include "GcodeProgram.h"

#include "../board/WorkMaterial.h"
#include "../tools/Tool.h"

#include <string>
#include <vector>

namespace adza::machine {
struct MachineProfile;
}

namespace adza::gcode {

struct ToolChangeRewrite {
    std::string text;               ///< programa con los M6 convertidos (mismas líneas)
    int count = 0;                  ///< cambios de herramienta convertidos
    std::vector<int> lines;         ///< línea (1 = primera) de cada cambio
    std::vector<std::string> tools; ///< herramienta de cada cambio ("T2"; vacío si no consta)
    Diagnostics diagnostics;        ///< una advertencia por cambio
};

/// Convierte cada M6 en «M5 M0» (husillo parado y pausa) con un comentario que pide
/// cambiar la herramienta y medir Z. La línea se conserva en su sitio: las líneas de
/// los avisos del parser siguen coincidiendo con las del archivo original.
ToolChangeRewrite rewriteToolChanges(const std::string &text);

/// Herramientas del programa, para simularlo con su diámetro real: las de los comentarios
/// de cabecera de Fusion («(T1  D=6 CR=0 - ZMIN=-3 - flat end mill)», «TAPER=45deg» en las
/// de chaflán) y las palabras T que las seleccionan. Cada entrada vale desde su línea.
struct ProgramTools {
    std::vector<std::pair<int, tools::Tool>> byLine;   ///< (línea desde la que vale, herramienta), en orden
    Diagnostics diagnostics;                           ///< qué herramientas se usan y cuáles no constan
};

/// Fresa que se supone cuando el programa no describe la herramienta (1/8", plana).
tools::Tool defaultProgramTool();

ProgramTools programTools(const std::string &text);

/// ¿Parece un programa de láser? Usa M4 (potencia dinámica) para cortar, o corta con M3 sin bajar
/// nunca de Z0 (una fresa así no cortaría nada: es un láser que se enciende con M3, como el husillo).
bool looksLikeLaser(const Program &p);

/// Comprueba el programa frente al material y la máquina (si se da). Solo advertencias.
Diagnostics checkAgainstStock(const Program &p, const board::WorkMaterial &material,
                              const machine::MachineProfile *machine);

} // namespace adza::gcode
