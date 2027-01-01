// SPDX-License-Identifier: MIT
// Alineación por secciones (modo Sender estándar): una placa más grande que el recorrido de
// la máquina (p. ej. 45 × 28 cm en una de 30 × 20) se corta por partes, moviéndola entre una
// y otra.
//
//   * El programa se parte en TRAYECTORIAS: cada vez que la herramienta entra en el material
//     hasta que sale.
//   * Cada SECCIÓN es un rectángulo de la placa (como mucho del tamaño del recorrido; puede
//     salir de la placa) que se coloca dentro de la máquina. Una trayectoria que cabe entera en
//     alguna sección va entera (se copian sus líneas) en la primera que la contiene. Si no
//     cabe en ninguna, se PARTE en el borde de las secciones (con el radio de la herramienta):
//     cada TROZO va a la sección que lo contiene, entra desde arriba hasta la Z que tenía el
//     original en ese punto y, si se quiere, repasa un poco del trozo anterior (traslape).
//     La unidad de reparto, de programa y de «hecho» es el trozo (una trayectoria entera es un
//     trozo).
//   * Tres FIDUCIALES (agujeros dentro de la placa) se miden con la sonda 3D en cada
//     colocación: el ajuste rígido (giro + desplazamiento, sin escala) lleva el programa de la
//     placa a la máquina. Tienen que quedar al alcance desde todas las secciones.
//   * Los trozos que pasarían por un fiducial lo destruirían: se apartan para la última
//     sección. Lo que no cubre ninguna sección se señala.
//
// Coordenadas: las de la placa (las del programa ya colocado en el material, X0 Y0 en su
// esquina inferior izquierda). Las de cada colocación, las de trabajo de la máquina.
#pragma once

#include "../Diagnostics.h"
#include "../gcode/GcodeProgram.h"
#include "../gcode/Transform.h"
#include "../geometry/Geometry.h"
#include "Calibration.h"

#include <functional>
#include <string>
#include <vector>

namespace adza::calib {

/// Una trayectoria de un programa: de la entrada en el material a la salida.
struct Trajectory {
    int id = 0;                 ///< índice global (todos los programas, en orden)
    int program = 0;            ///< programa al que pertenece
    int firstLine = 0, lastLine = 0;   ///< líneas del programa (1 = primera), incluidas
    size_t firstMove = 0, lastMove = 0;
    double toolDiameter = 3.175;
    geo::BBox bounds;           ///< lo que corta, ensanchado con el radio de la herramienta
    double startX = 0, startY = 0;
    double feed = 0, spindle = 0;
    int spindleDir = 0;
    bool laser = false;         ///< de láser (M4, o M3 en un programa de láser): corta a su Z, sin entrar ni salir
};

/// Herramienta por línea (la del programa; vacío = `defaultDiameter`).
struct ToolAt {
    int line = 1;
    double diameter = 3.175;
};

/// Parte un programa en trayectorias (ids desde `firstId`).
std::vector<Trajectory> splitTrajectories(const gcode::Program &p, int program, int firstId,
                                          const std::vector<ToolAt> &tools, double defaultDiameter = 3.175);

// Section y SectionPlan (los datos que se guardan en el proyecto) están en Calibration.h.

/// Un trozo: una trayectoria entera o la parte de ella que corta una sección.
struct Piece {
    int id = 0;                     ///< índice en SectionAssignment::pieces (y en SectionPlan::done)
    int trajectory = 0;             ///< trayectoria de la que sale
    int program = 0;
    int section = -1;               ///< sección que lo corta (−1 = no lo cubre ninguna)
    bool whole = true;              ///< la trayectoria entera: se copian sus líneas del programa
    bool hazard = false;            ///< pasaría por un fiducial: al final de la última sección
    bool startsAtCut = false, endsAtCut = false;
    /// Trozos de una trayectoria partida: su recorrido (placa, mm), ya con el traslape del
    /// principio, y el avance de cada tramo (pts.size() − 1)
    std::vector<cam::Point3> pts;
    std::vector<double> feeds;
    double overlapLength = 0;       ///< mm repasados del trozo anterior
    size_t firstMove = 0, lastMove = 0;   ///< movimientos del programa que toca (sin el traslape)
    double toolDiameter = 3.175;
    geo::BBox bounds;               ///< lo que corta, con el radio de la herramienta
};

/// Reparto de las trayectorias, en trozos, entre las secciones.
struct SectionAssignment {
    std::vector<Piece> pieces;
    std::vector<int> owner;             ///< por trozo: sección que lo corta (−1 = ninguna)
    std::vector<int> unplaceable;       ///< trozos que no cubre ninguna sección (ni están hechos)
    std::vector<int> fiducialHazard;    ///< trozos que pasarían por un fiducial (van en la última sección)
    std::vector<int> splitTrajectories; ///< trayectorias partidas en varios trozos
    int doneCount = 0;                  ///< trozos hechos
    std::vector<int> perSection;        ///< cuántos trozos corta cada sección (sin los hechos)
};

/// ¿La trayectoria pasa a menos del radio del fiducial + el de su herramienta + `margin`?
bool destroysFiducial(const Trajectory &t, const gcode::Program &p, const std::vector<geo::Point> &fiducials,
                      double fiducialDiameter, double margin = 0.5);

/// Reparte: una trayectoria que cabe entera en una sección va entera a la primera que la
/// contiene (si pasa por un fiducial, solo a la última). La que no cabe se parte en el borde de
/// las secciones: cada parte va a la sección que la contiene (siguiendo en la misma mientras
/// se pueda; cerca de un fiducial, solo la última). Los arcos ya vienen en tramos de 0,002 mm.
/// `programs[t.program]` = el programa de cada trayectoria. `done` del plan se aplica por trozo.
SectionAssignment assignSections(const SectionPlan &plan, const std::vector<Trajectory> &all,
                                 const std::vector<const gcode::Program *> &programs);

/// Firma de lo que decide los trozos: programas, secciones, fiduciales y traslape.
std::string sectionsKey(const std::string &programsKey, const SectionPlan &plan);

/// Comprobaciones del plan contra el recorrido de la máquina ($130/$131): tamaño de la sección,
/// tres fiduciales dentro de la placa y no alineados, y al alcance desde cada sección (la
/// sección y los fiduciales caben a la vez en el recorrido) y desde la primera colocación (con
/// la esquina X0 Y0). Errores = no se puede cortar así.
Diagnostics checkSectionPlan(const SectionPlan &plan, double boardW, double boardH, double travelX, double travelY);

/// Precisión de la alineación con estos fiduciales. El ajuste es rígido (giro + desplazamiento):
/// dos fiduciales separados bastan y pueden estar alineados (p. ej. en la franja donde se cruzan
/// dos secciones). El giro se mide con un error ≈ σ / d (d = separación máxima entre fiduciales,
/// σ ≈ 0,02 mm la de cada medición) y lleva a un error en el extremo de la sección ≈ (distancia
/// del extremo al centro de los fiduciales) × σ / d.
constexpr double kFiducialSigma = 0.02;
/// Separación máxima entre dos fiduciales (mm).
double fiducialSeparation(const std::vector<geo::Point> &fiducials);
/// Error estimado (mm) en el punto de la sección `s` más lejano del centro de los fiduciales.
double sectionEdgeError(const Section &s, const std::vector<geo::Point> &fiducials, double sigma = kFiducialSigma);
/// El mayor de todas las secciones.
double planEdgeError(const SectionPlan &plan, double sigma = kFiducialSigma);

/// «Sugerir» fiduciales: si todas las secciones se cruzan en una franja estrecha (lado corto < 60
/// mm), tres a lo largo de ella, lo más separados posible (alineados: no importa); si no, false.
bool suggestFiducialsInOverlap(const SectionPlan &plan, double boardW, double boardH, std::vector<geo::Point> &out);

/// Colocación prevista de una sección antes de medirla: la placa movida para que la esquina
/// inferior izquierda de la sección quede en X0 Y0 de trabajo.
Rigid2D nominalPlacement(const Section &s);

/// Programa de una sección: los trozos `ids` del programa (en su orden), cada uno precedido de
/// subir a `safeZ`, ir a su entrada y fijar su avance y husillo. Un trozo entero copia las
/// líneas de su trayectoria; uno partido baja con el avance de entrada hasta la Z que tenía el
/// original en su primer punto y sigue en G1. Necesita un programa en mm y absoluto (G21 G90).
/// `lineTrajectory` da, por línea del resultado, el trozo (o −1). Las coordenadas siguen siendo
/// las de la placa: se llevan a la máquina con transformProgram() y el ajuste de la sección.
struct SectionProgram {
    std::string text;
    std::vector<int> lineTrajectory;   ///< por línea: id del trozo (−1 = ir, volver, cabecera)
    Diagnostics diagnostics;
};
SectionProgram sectionProgram(const std::string &text, const gcode::Program &p, const std::vector<Trajectory> &all,
                              const std::vector<Piece> &pieces, const std::vector<int> &ids, double safeZ = 5.0);

/// Trozos hechos a partir de las líneas confirmadas por GRBL (`confirmed[i]` = línea i+1 del
/// programa de la sección): un trozo está hecho si todas sus líneas lo están.
std::vector<int> trajectoriesConfirmed(const SectionProgram &sp, const std::vector<char> &confirmed);

/// Herramienta con la que se taladran los fiduciales.
struct FiducialDrillOptions {
    enum class Tool { Drill, EndMill };
    Tool tool = Tool::Drill;
    double toolDiameter = 6;        ///< la fresa (con broca, el del fiducial)
    double helixPitch = 0.5;        ///< bajada por vuelta de la hélice (mm)
    double feed = 300;              ///< avance de la fresa (mm/min)
    double plungeFeed = 150;        ///< bajada de la broca (mm/min)
    double spindle = 10000;
};

/// Profundidad de los fiduciales: la que necesita la bola de la sonda 3D para tocar la pared del
/// agujero (como mucho, atravesar el material).
double fiducialDrillDepth(double thickness, double ballRadius, double contactDepth = 0);

/// Programa que taladra los fiduciales en `centers` (trabajo), con broca (una bajada) o con
/// fresa: entrada desde el centro con rampa, hélice G2 (paso `helixPitch`) hasta la profundidad,
/// una vuelta más a la profundidad (pared limpia y diámetro exacto) y salida por el centro a Z
/// seguro. Si el agujero es mucho mayor que la fresa, varios anillos en hélice del centro hacia
/// fuera (cada uno solapa el anterior) para vaciarlo entero. Solo G90. Errores y avisos en `d`
/// (fresa mayor que el agujero: error; igual: taladro directo con aviso; longitud/diámetro > 5: aviso).
std::string fiducialDrillProgram(const std::vector<geo::Point> &centers, double holeDiameter, double depth, double safeZ,
                                 const FiducialDrillOptions &o, Diagnostics &d);

/// Taladros finos para marcar con el láser: pasantes (el haz se ve caer por el agujero), el espesor
/// de la placa + `extra` mm en la base.
double fineFiducialDrillDepth(double thickness, double extra = 0.3);

// --- Corte por secciones con láser -----------------------------------------------------------
// Los fiduciales se registran a mano con el puntero láser: el operador centra el haz en cada
// taladro fino y confirma. Lo que se guarda es la posición del husillo + el desfase láser↔husillo
// del perfil (el marco de siempre: el del husillo). Los archivos de láser se llevan a la máquina con
// el ajuste y después −desfase. Así el desfase se cancela: el haz cae exactamente donde lo marcó el
// operador aunque el desfase guardado tenga error. Ese error solo afecta a lo que se haga con el
// husillo en esa colocación.

/// Afín placa → trabajo para un archivo de la sección: el ajuste rígido `t` y, si es de láser,
/// desplazado −(`offX`, `offY`) (el husillo va a donde el haz queda sobre el punto).
gcode::Affine2D sectionAffine(const Rigid2D &t, bool laser, double offX, double offY);

/// Desfase entre una herramienta y el husillo a partir de pares de posiciones de máquina:
/// `holes[i]` = donde el husillo hizo el agujero i; `spindleAt[i]` = posición del husillo con la otra
/// herramienta (sonda, láser) centrada en él. Desfase = media de (agujero − husillo). `ok` si la
/// dispersión entre pares es como mucho `maxSpread` y el desfase como mucho `maxOffset` (si no, la
/// placa se movió o un agujero salió desviado: `message` lo dice).
struct ToolOffsetEstimate {
    bool ok = false;
    double dx = 0, dy = 0;
    double spread = 0;      ///< mayor distancia de un par a la media (mm)
    int n = 0;
    std::string message;
};
ToolOffsetEstimate estimateToolOffset(const std::vector<geo::Point> &holes, const std::vector<geo::Point> &spindleAt,
                                      double maxSpread = 0.15, double maxOffset = 200.0);

/// Se midieron los fiduciales con la sección equivocada elegida: la última medición
/// (`lastFitSection`) pasa a la sección `target` (con su ajuste, residuo, medidas y desfase de
/// trabajo), y la sección en la que se guardó vuelve a como estaba antes de medir (si sigue con
/// esa medición; si no, no se toca). La que tenía `target` queda en `lastFitPrevious` (se puede
/// volver a asignar). Nada se borra. Devuelve false (con el motivo en `why`) si no hay medición
/// que asignar o `target` no vale.
bool assignLastMeasurement(SectionPlan &plan, int target, std::string *why = nullptr);

/// Recorrido de un trozo (placa, mm, con Z): el de sus movimientos de corte si es una trayectoria
/// entera, o sus puntos si es la parte de una partida.
std::vector<cam::Point3> pieceGeometry(const Piece &pc, const std::vector<const gcode::Program *> &programs);

/// Al recargar un programa: empareja los trozos nuevos con los antiguos por geometría (la misma
/// secuencia de puntos y Z a menos de `tol` mm y la misma herramienta). Los iguales conservan su
/// «hecho»; los demás quedan por hacer.
struct DoneRemap {
    std::vector<char> done;     ///< por trozo nuevo
    int same = 0;               ///< trozos nuevos iguales a uno antiguo
    int keptDone = 0;           ///< de ellos, hechos (se conservan)
    int changed = 0;            ///< nuevos o cambiados (por hacer)
    int removed = 0;            ///< antiguos sin pareja (ya no están)
    int lostDone = 0;           ///< hechos que ya no están o cambiaron
};
DoneRemap remapDone(const SectionAssignment &oldA, const std::vector<const gcode::Program *> &oldPrograms,
                    const std::vector<char> &oldDone, const SectionAssignment &newA,
                    const std::vector<const gcode::Program *> &newPrograms, double tol = 0.01);

/// Tipo de una operación (para el orden): taladro (solo bajadas en Z), otra (vaciados,
/// grabados, contornos que no atraviesan) o pasante (llega a menos de 0,1 mm del fondo de la
/// placa: libera material, va al final).
enum class OpKind : char { Drill = 0, Other = 1, Through = 2 };
/// Tipo de cada trozo con su geometría (`thickness` = espesor de la placa).
std::vector<OpKind> classifyPieces(const SectionAssignment &a, const std::vector<const gcode::Program *> &programs,
                                   double thickness);

/// Una operación de una sección: trozos consecutivos (en el orden del programa) del mismo
/// programa, herramienta y tipo. Es un archivo del corte; entre dos de herramientas distintas,
/// cambio de herramienta con su cero Z.
struct CutGroup {
    int section = -1;
    int program = 0;
    double tool = 0;            ///< Ø de la herramienta
    OpKind kind = OpKind::Other;
    std::vector<int> pieces;    ///< en el orden en que se cortan
};
/// Operaciones de la sección `section` con los trozos `ids` (en su orden): tramos CONSECUTIVOS del
/// mismo programa, herramienta y tipo (nunca junta tramos separados por otra operación, que
/// cambiaría el orden del programa). `kinds` vacío = todo «otra».
std::vector<CutGroup> groupPieces(const SectionAssignment &a, const std::vector<int> &ids, int section,
                                  const std::vector<OpKind> &kinds = {});
/// Orden de las operaciones de una sección. `automatic` = false: tal cual (el de importación).
/// Automático: dentro de cada programa se respeta su orden; entre programas, primero los taladros,
/// después lo demás y lo pasante al final; a igualdad, la herramienta que ya está montada
/// (`lastTool`) y después el orden de importación. Así se cambia de herramienta lo menos posible
/// sin adelantar nunca un contorno pasante.
std::vector<CutGroup> orderGroups(std::vector<CutGroup> groups, bool automatic, double lastTool);
/// Cambios de herramienta de una secuencia (empezando con `lastTool` montada; 0 = ninguna).
int toolChanges(const std::vector<CutGroup> &order, double lastTool = 0);
/// Orden previsto de lo que falta, sección por sección en su orden: primero, en todas las
/// secciones, los programas que no se mezclan (`noMix[p]`); después los demás. `idsOf(k)` = trozos
/// por cortar de la sección k. Cada sección sigue con la herramienta con que acabó la anterior.
std::vector<CutGroup> plannedCutOrder(const SectionAssignment &a, int sections, const std::vector<char> &noMix,
                                      bool automatic, double lastTool, const std::function<std::vector<int>(int)> &idsOf,
                                      const std::vector<OpKind> &kinds = {});

/// Un paso del plan de corte: una operación en una sección, con su clave estable (para el orden a
/// mano) y, si lo hay, un aviso o un error crítico de su posición en el plan.
struct PlanStep {
    CutGroup g;
    std::string key;            ///< «S<sección>|<programa>|<Ø>|<tipo>|<n.º>»
    std::string issue;          ///< aviso (vacío = ninguno)
    bool critical = false;      ///< el orden no se puede usar así
    bool hazard = false;        ///< pasa por un fiducial
};
/// Plan de corte de lo que falta: el orden automático según la estrategia (`byOperation`: cada
/// operación en todas las secciones antes de la siguiente; si no, sección a sección, con «No
/// mezclar» de `noMix`), reordenado con `manualOrder` (claves; las que falten van al final en su
/// orden automático) y comprobado: un pasante antes de otra operación de su sección = aviso; lo
/// que pasa por un fiducial antes de pasos de otras secciones = error crítico.
std::vector<PlanStep> cutPlanSteps(const SectionAssignment &a, int sections, bool byOperation, const std::vector<char> &noMix,
                                   bool automatic, double lastTool, const std::function<std::vector<int>(int)> &idsOf,
                                   const std::vector<OpKind> &kinds, const std::vector<std::string> &programNames,
                                   const std::vector<std::string> &manualOrder);
/// Veces que hay que colocar la placa siguiendo el plan (cambios de sección + 1).
int placementsOf(const std::vector<PlanStep> &steps);

/// Firma de los programas (para saber si `done` sigue valiendo).
std::string programsKey(const std::vector<std::string> &texts);

} // namespace adza::calib
