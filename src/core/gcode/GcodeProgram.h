// SPDX-License-Identifier: MIT
// Lector y validador de G-code (dialecto GRBL 1.1) y planificador de
// movimientos para la simulación y la estimación de tiempo.
//
// El planificador imita el de GRBL: velocidades limitadas por eje, aceleración
// trapezoidal, velocidad en las uniones según la desviación de unión ($11) y
// un búfer de anticipación finito. Las paradas obligatorias (inicio, M0,
// G4, cambios del husillo y fin) llevan la velocidad a cero. El resultado es
// una ESTIMACIÓN: la máquina real puede diferir unos pocos por ciento.
//
// Coordenadas: las del programa (sistema de trabajo activo), en mm.
#pragma once

#include "../Diagnostics.h"
#include "../cam/Toolpath.h"

#include <string>
#include <vector>

namespace adza::gcode {

enum class MoveKind {
    Rapid,     ///< G0
    Feed,      ///< G1 / G2 / G3 (los arcos se dividen en tramos rectos)
    Probe,     ///< G38.x (se simula el recorrido completo)
};

struct Move {
    cam::Point3 from, to;
    MoveKind kind = MoveKind::Rapid;
    double feed = 0;        ///< mm/min programado (avances)
    double spindle = 0;     ///< valor S vigente
    int spindleDir = 0;     ///< 0 apagado, 3 horario, 4 antihorario (láser dinámico)
    int line = 0;           ///< línea del archivo (1 = primera)
    double t0 = 0, t1 = 0;  ///< instante de inicio y fin (s) según el planificador

    bool cutting() const { return kind != MoveKind::Rapid && spindleDir != 0 && spindle > 0; }
};

enum class EventKind {
    Pause,        ///< M0 (o M1): el programa espera al operador
    Dwell,        ///< G4
    Spindle,      ///< M3/M4/M5 o cambio de S con el husillo en marcha
    Marker,       ///< comentario «ADZA:...»
    End,          ///< M2/M30
};

struct Event {
    EventKind kind = EventKind::Marker;
    int line = 0;
    size_t moveIndex = 0;   ///< se produce antes del movimiento con este índice
    double time = 0;        ///< instante (s)
    double seconds = 0;     ///< G4: duración
    std::string text;       ///< pausa: último comentario anterior; marcador: su texto
};

/// Límites de la máquina para el planificador.
struct MotionLimits {
    double maxRateXY = 1000;        ///< mm/min ($110/$111)
    double maxRateZ = 500;          ///< mm/min ($112)
    double accelXY = 200;           ///< mm/s² ($120/$121)
    double accelZ = 100;            ///< mm/s² ($122)
    double junctionDeviation = 0.01;///< mm ($11)
    double arcTolerance = 0.002;    ///< mm ($12)
    int plannerBlocks = 15;         ///< bloques de anticipación (GRBL 8 bits: 16; 32 bits: más)
};

struct Program {
    std::vector<Move> moves;
    std::vector<Event> events;
    Diagnostics diagnostics;        ///< `line` = línea del archivo
    int lineCount = 0;

    double motionSeconds = 0;       ///< movimiento según el planificador
    double dwellSeconds = 0;        ///< esperas G4
    double totalSeconds = 0;        ///< movimiento + esperas (sin las pausas M0)
    int pauseCount = 0;
    double cutLength = 0;           ///< mm con la herramienta cortando (o el láser encendido)
    double feedLength = 0;          ///< mm en avance (G1/G2/G3)
    double rapidLength = 0;         ///< mm en rápido
    double minZ = 0, maxZ = 0;
    bool hasBounds = false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;   ///< de todos los movimientos
    /// Programa de láser (lo fija quien lo carga: el operador o looksLikeLaser()). En él cualquier
    /// avance con el láser encendido, con M3 o con M4, corta a cualquier Z (no hace falta bajar de Z0).
    bool laser = false;

    bool ok() const { return !hasErrors(diagnostics); }
    /// Posición de la herramienta en el instante t (s).
    cam::Point3 positionAt(double t, size_t *moveIndex = nullptr) const;
};

/// Resultado de arcPoints().
enum class ArcCheck {
    Ok,
    ImpossibleRadius,   ///< R demasiado pequeño para esos puntos (GRBL: error:33)
    RadiusMismatch,     ///< el final no está a la misma distancia del centro (GRBL: error:33); se dibuja igual
};

/// Puntos de un arco G2/G3 (sin el de partida; el último es `to`) en el plano de GRBL: 17 (X, Y;
/// I, J), 18 (Z, X; K, I) o 19 (Y, Z; J, K). `offA` y `offB` son los desplazamientos al centro en
/// ese orden de ejes; el eje restante avanza en línea recta (hélice). Cuerdas con desviación ≤ `tol`.
ArcCheck arcPoints(const cam::Point3 &from, const cam::Point3 &to, int plane, bool cw, bool useR, double R, double offA,
                   double offB, double tol, std::vector<cam::Point3> &out, double *radiusError = nullptr);

/// Interpreta y planifica un programa.
Program parseProgram(const std::string &text, const MotionLimits &limits);

/// Texto de comentario apto para cualquier emisor: ASCII, sin paréntesis
/// (las tildes se quitan, «°» → "deg", «Ø» → "D", etc.).
std::string asciiComment(const std::string &utf8);

/// Número con `decimals` decimales como máximo, sin ceros finales ni "-0".
std::string formatNumber(double v, int decimals = 4);

/// «1 h 02 min», «12 min 30 s», «45 s».
std::string formatDuration(double seconds);

} // namespace adza::gcode
