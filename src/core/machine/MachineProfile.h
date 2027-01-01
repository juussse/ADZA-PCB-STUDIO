// SPDX-License-Identifier: MIT
// Perfil de máquina CNC y configuración de sondas.
//
// Un perfil describe una máquina física concreta. Se guarda de forma
// independiente de los proyectos para reutilizarlo (ver MachineProfileStore
// en la aplicación). Todos los valores en mm, mm/min y RPM.
#pragma once

#include "../Diagnostics.h"

#include <string>
#include <vector>

namespace adza::machine {

enum class ControllerType {
    Grbl11,      ///< GRBL 1.1 (incluye variantes de 32 bits compatibles con 1.1h)
};

enum class ProbeType {
    /// Sonda de continuidad eléctrica (pinza a la herramienta + cable al cobre
    /// o placa de contacto). Solo detecta contacto con superficies conductoras.
    Continuity,
    /// Sonda 3D mecánica con punta esférica: dispara al desviarse en X, Y o Z,
    /// sobre cualquier material.
    Mechanical3D,
};

struct ProbeConfig {
    std::string name;
    ProbeType type = ProbeType::Continuity;
    bool enabled = true;

    /// Diámetro de la punta esférica (3D) o de la herramienta usada como
    /// palpador (continuidad). mm.
    double tipDiameter = 0.0;
    /// Espesor de la placa de contacto (continuidad con placa). 0 si se toca
    /// directamente el cobre de la PCB. mm.
    double plateThickness = 0.0;
    /// Desfase en Z entre el punto de disparo y la referencia de la
    /// herramienta (3D: longitud relativa de la sonda frente a la fresa). mm.
    double zOffset = 0.0;
    /// Desfase en XY de la punta respecto al eje del husillo (mm): la bola está en husillo + (X, Y).
    /// Lo medido con la sonda se corrige sumándolo. Se calibra midiendo los fiduciales recién
    /// taladrados (Calibración → Secciones).
    double offsetX = 0.0, offsetY = 0.0;
    std::string offsetDate;   ///< cuándo se calibró (vacío = nunca)

    double seekFeed = 100.0;     ///< avance de búsqueda (mm/min)
    double latchFeed = 20.0;     ///< avance lento de la segunda aproximación (mm/min)
    double maxTravel = 10.0;     ///< recorrido máximo de búsqueda (mm)
    double retract = 1.0;        ///< retroceso tras el contacto (mm)

    /// Repetibilidad estimada por el usuario (mm, 1σ). 0 = no medida.
    /// Se usará para calcular la incertidumbre de calibración.
    double repeatability = 0.0;

    /// Capacidades que se derivan del tipo; no editables.
    bool canMeasureXY() const { return type == ProbeType::Mechanical3D; }
    bool canMeasureZ() const { return true; }
    bool requiresConductiveTarget() const { return type == ProbeType::Continuity; }
};

struct MachineProfile {
    int schemaVersion = 1;
    std::string name;
    std::string model;                      ///< descripción libre (p. ej. "Genmitsu 3020-PRO MAX V2")
    ControllerType controller = ControllerType::Grbl11;
    std::string firmwareNotes;              ///< p. ej. "GRBL 1.1h, 32 bits"

    // --- Área útil (recorrido) -------------------------------------------
    double travelX = 300.0;
    double travelY = 200.0;
    double travelZ = 80.0;
    bool homingAvailable = false;

    // --- Cinemática ------------------------------------------------------
    double maxFeedXY = 1000.0;              ///< mm/min
    double maxFeedZ = 500.0;                ///< mm/min
    double spindleMinRpm = 0.0;
    double spindleMaxRpm = 10000.0;

    // --- Comunicación ----------------------------------------------------
    int baudRate = 115200;

    // --- Dinámica (para estimar tiempos como el planificador de GRBL) ----
    double accelXY = 200.0;                 ///< mm/s² ($120/$121)
    double accelZ = 100.0;                  ///< mm/s² ($122)
    double junctionDeviation = 0.01;        ///< mm ($11)

    // --- Seguridad -------------------------------------------------------
    double safeZ = 5.0;                     ///< altura segura por defecto sobre el material (mm)
    /// Altura (sobre el cero de trabajo) para cambiar de herramienta, en las
    /// pausas y al terminar. Debe dejar sitio para sacar la fresa.
    double toolChangeZ = 20.0;

    // --- Programa --------------------------------------------------------
    double spindleSpinup = 3.0;             ///< s de espera tras encender el husillo (G4)
    /// Valor de S que corresponde a la potencia máxima del láser ($30 con el
    /// módulo láser y $32=1).
    double laserMaxS = 1000.0;
    /// El láser usa la misma escala de S que el husillo ($30 compartido): su
    /// potencia máxima es la S del husillo máximo y no se toca $30 al cambiar de modo.
    bool laserSharesSpindleMax = true;
    /// S fijo del puntero láser (potencia mínima visible para centrar y enfocar).
    double laserPointerS = 45.0;
    /// Activar el modo láser de GRBL ($32=1) antes de los archivos de láser y
    /// desactivarlo ($32=0) antes de los de fresa, automáticamente.
    bool autoLaserMode = true;
    /// Desfase láser↔husillo (mm, ejes de la máquina): el punto del láser está en la posición del
    /// husillo + este desfase. Se mide taladrando un agujero fino con la broca y centrando después
    /// el haz en él (desfase = agujero − posición del husillo con el haz centrado). En el corte por
    /// secciones, los archivos de láser se desplazan −desfase para que el haz caiga donde manda el
    /// programa. Fecha vacía = sin calibrar.
    double laserOffsetX = 0.0, laserOffsetY = 0.0;
    std::string laserOffsetDate;
    bool laserOffsetKnown() const { return !laserOffsetDate.empty(); }

    /// S que corresponde al 100 % del láser.
    double effectiveLaserMaxS() const { return laserSharesSpindleMax ? spindleMaxRpm : laserMaxS; }

    // --- Sondas ----------------------------------------------------------
    std::vector<ProbeConfig> probes;
    int activeProbe = -1;                   ///< índice en `probes`, -1 = ninguna

    const ProbeConfig *activeProbeConfig() const
    {
        return activeProbe >= 0 && activeProbe < static_cast<int>(probes.size()) ? &probes[activeProbe] : nullptr;
    }
};

/// Comprueba la coherencia del perfil. Los errores impiden usarlo para
/// generar o enviar trabajos; las advertencias deben revisarse.
Diagnostics validate(const MachineProfile &p);

/// Perfil inicial para la Genmitsu 3020-PRO MAX V2 con los datos aportados
/// por el usuario (recorrido 300 × 200 × 180 mm, GRBL 1.1h de 32 bits) y una
/// sonda de cada tipo. Los avances y la velocidad del husillo son valores
/// conservadores que deben verificarse con los parámetros $110–$112 y $30
/// del controlador.
MachineProfile genmitsu3020ProMaxV2();

ProbeConfig defaultContinuityProbe();
ProbeConfig default3DProbe();

const char *controllerName(ControllerType c);
const char *probeTypeName(ProbeType t);

} // namespace adza::machine
