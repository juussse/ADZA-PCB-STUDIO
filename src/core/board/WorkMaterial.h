// SPDX-License-Identifier: MIT
// Modo de trabajo y material base del modo «Sender estándar».
//
// Modo PCB: el flujo de siempre (capas Gerber/Excellon → placa → operaciones).
// Modo Sender estándar: se trabaja con G-code ya generado (Fusion y similares) sobre
// un material base. Coordenadas de trabajo: X0 Y0 en la esquina inferior izquierda
// del material y Z = 0 en su superficie superior; el material ocupa Z ∈ [−grosor, 0].
#pragma once

#include "../Diagnostics.h"

namespace adza::machine {
struct MachineProfile;
}

namespace adza::board {

enum class WorkMode { Pcb, Standard };

enum class MaterialType { Wood, Metal, Plastic, Other };

/// Material base del modo estándar (mm).
struct WorkMaterial {
    MaterialType type = MaterialType::Wood;
    double width = 200.0;       ///< X
    double height = 150.0;      ///< Y
    double thickness = 18.0;    ///< Z (altura del material)

    bool operator==(const WorkMaterial &o) const
    {
        return type == o.type && width == o.width && height == o.height && thickness == o.thickness;
    }
    bool operator!=(const WorkMaterial &o) const { return !(*this == o); }
};

/// Sondas con las que se puede medir el material.
struct ProbeUse {
    bool continuity = false;    ///< el material conduce: la fresa cierra el circuito al tocarlo
    bool probe3d = true;        ///< sonda 3D (palpador): sirve con cualquier material
};

/// Madera, plástico y otros no conducen: solo la sonda 3D. El metal admite las dos.
ProbeUse probesFor(MaterialType t);

/// Comprueba el material frente a la máquina (si se da): medidas válidas, que quepa en
/// el recorrido X/Y y que su altura deje sitio a la herramienta en Z.
Diagnostics validate(const WorkMaterial &m, const machine::MachineProfile *machine);

/// Colores del material en la simulación: superficie y fondo de un corte profundo.
struct Rgb {
    int r = 0, g = 0, b = 0;
};
Rgb materialSurfaceColor(MaterialType t);
Rgb materialDeepColor(MaterialType t);

const char *workModeName(WorkMode m);
const char *materialTypeName(MaterialType t);
/// Clave estable para guardar en el proyecto ("wood", "metal", "plastic", "other").
const char *materialTypeKey(MaterialType t);
MaterialType materialTypeFromKey(const char *key);

} // namespace adza::board
