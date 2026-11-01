// SPDX-License-Identifier: MIT
// Rutinas de sondeo de la calibración. Generan las órdenes de GRBL, las
// envían por una interfaz síncrona (GrblIO) y deciden el siguiente paso con
// las respuestas: la misma lógica sirve para la máquina simulada y, en la
// Etapa G, para la real.
//
// Seguridad:
//   * cada bajada o acercamiento se hace con G38.3 (se detiene al tocar) y,
//     si toca, se repite despacio con G38.2 para la medida fina;
//   * los desplazamientos son a una altura medida sobre la superficie;
//   * cualquier error o alarma de GRBL detiene la rutina;
//   * la rutina se puede cancelar entre órdenes.
#pragma once

#include "../machine/MachineProfile.h"
#include "../sim/VirtualCnc.h"
#include "Calibration.h"

#include <functional>
#include <string>
#include <vector>

namespace adza::calib {

/// Respuesta de GRBL ya interpretada. Las posiciones de sonda en TRABAJO.
struct GrblReply {
    bool ok = true;
    std::string text;
    bool probed = false;        ///< la respuesta trae [PRB:…]
    bool contact = false;       ///< la sonda disparó
    double x = 0, y = 0, z = 0;
};

class GrblIO {
public:
    virtual ~GrblIO() = default;
    /// Envía una línea y espera su respuesta.
    virtual GrblReply send(const std::string &line) = 0;
};

/// Lee «[PRB:x,y,z:1]» (coordenadas de máquina). Devuelve false si no hay.
bool parsePrb(const std::string &text, double &x, double &y, double &z, bool &contact);

/// GrblIO sobre la máquina virtual (pruebas y ensayo).
class VirtualCncIO : public GrblIO {
public:
    explicit VirtualCncIO(sim::VirtualCnc &c) : cnc_(c) {}
    GrblReply send(const std::string &line) override;

private:
    sim::VirtualCnc &cnc_;
};

/// Estado de un punto de una rutina (para dibujarlo: pendiente en rojo, medido en verde,
/// fallido en naranja).
enum class PointState { Pending, Measured, Failed };

struct RoutineContext {
    GrblIO *io = nullptr;
    machine::ProbeConfig probe;
    double boardThickness = 1.6;
    /// Bajada máxima (mm) desde donde está la sonda al empezar para encontrar la superficie. Las
    /// rutinas no suponen que el cero Z esté fijado: lo primero es bajar vigilando (G38.3) desde
    /// la posición actual, y todas las alturas (Z seguro, profundidades) son relativas a lo
    /// medido. Si no toca nada en esa distancia, se detienen sin moverse más.
    double surfaceSearch = 40;
    std::function<void(double fraction, const std::string &message)> progress;
    std::function<bool()> cancelled;
    /// Puntos de la rutina (trabajo): al empezar, todos los previstos como pendientes; después,
    /// cada uno medido (en su posición medida) o fallido (donde falló). Opcional.
    std::function<void(int index, PointState state, double x, double y)> point;
    /// Cada orden enviada con su respuesta y el paso en que se envió (registro en vivo). Opcional.
    std::function<void(const std::string &step, const std::string &line, const std::string &reply, bool ok)> command;
};

struct RoutineResult {
    bool ok = false;
    /// Z de trabajo de la superficie medida al empezar (la referencia de la rutina).
    bool surfaceMeasured = false;
    double surfaceZ = 0;
    Diagnostics diagnostics;
    std::vector<std::string> log;   ///< órdenes enviadas y respuestas
};

// --- Mapa de alturas ------------------------------------------------------
struct HeightMapParams {
    double x0 = 0, y0 = 0, x1 = 100, y1 = 70;   ///< zona (trabajo)
    int nx = 5, ny = 4;                         ///< puntos por eje (≥ 2)
    double clearance = 2.0;                     ///< altura de desplazamiento sobre lo medido
    double searchBelow = 1.5;                   ///< se busca hasta tantos mm por debajo del punto de referencia
    /// Subida tras el primer contacto de la búsqueda rápida, antes de la medición
    /// precisa (mm). Menos subida = más rápido; demasiada poca no deja repetir el contacto.
    double retract = 1.0;
    /// Con la sonda de continuidad la herramienta es la sonda: el cero Z se
    /// fija en el punto de referencia (el primero que se mide). Con la 3D, no.
    bool setZeroAtReference = true;
    /// Punto de referencia (trabajo). Sin él, el centro de la zona.
    bool customReference = false;
    double refX = 0, refY = 0;
    /// Puntos activos (1) de la vista previa, índice j·nx + i. Vacío = todos. Los desactivados no
    /// se miden y el mapa sale de la triangulación de los medidos.
    std::vector<char> active;
};
struct HeightMapRun : RoutineResult {
    HeightGrid grid;
    bool zeroSet = false;
};
HeightMapRun probeHeightMap(RoutineContext &ctx, const HeightMapParams &p);

// --- Fiducial ancho: centro con 3 puntos ------------------------------------
struct HoleParams {
    double x = 0, y = 0;            ///< centro esperado (trabajo)
    double diameter = 3;            ///< nominal
    double clearance = 2.0;
    int passes = 2;                 ///< la segunda pasada parte del centro de la primera
    /// Si al bajar toca la superficie, se busca el agujero hasta tantos mm alrededor.
    double searchRadius = 2.0;
    /// Dirección hacia el interior de la placa: allí se mide la superficie
    /// junto al agujero (vector unitario).
    double towardX = 1, towardY = 0;
    /// Contacto con la pared: el centro de la bola tantos mm bajo la superficie medida (la bola
    /// toca la pared en su ecuador). 0 = a media altura entre la superficie y el fondo de la placa
    /// (lo de antes; el modo PCB). Corte por secciones: 1,2 mm.
    double contactDepth = 0;
};
struct HoleRun : RoutineResult {
    double cx = 0, cy = 0;
    double diameter = 0;            ///< medido
    double passShift = 0;           ///< diferencia entre las dos últimas pasadas
};
HoleRun probeHoleCenter(RoutineContext &ctx, const HoleParams &p);

// --- Bordes ---------------------------------------------------------------
struct EdgeRun : RoutineResult {
    EdgeResult edges;
};
EdgeRun probeEdges(RoutineContext &ctx, const EdgeSettings &s);

/// Desviación máxima esperada del canto a lo largo de los puntos de un borde (mm): la
/// separación entre el primero y el último por la tangente del giro máximo esperado.
double edgeExpectedDeviation(const EdgeSettings &s);
/// Retirada del canto mínima (la «distancia de salida» a la que se baja junto al borde) para
/// que, en los puntos que no vuelven a buscar el canto, la sonda o la herramienta montada no
/// caiga sobre el material: su radio + la desviación esperada + 2 mm.
double edgeRequiredRetreat(const EdgeSettings &s, double toolRadius);

/// Profundidad de la punta (bajo la superficie) para tocar una pared vertical
/// con la bola sin rozar la base, y radio horizontal efectivo del contacto.
/// Devuelve false si la bola es demasiado grande para el espesor.
bool wallProbeDepth(double ballRadius, double thickness, double &tipDepth, double &effectiveRadius);

} // namespace adza::calib
