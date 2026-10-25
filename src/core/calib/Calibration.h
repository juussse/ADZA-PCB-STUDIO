// SPDX-License-Identifier: MIT
// Calibración de la placa real (Etapa F).
//
// Tres mediciones independientes, por cara (la de arriba y la de abajo se
// calibran por separado: al voltear la placa todo cambia):
//   * Mapa de alturas: rejilla de alturas del cobre medidas con la sonda
//     (de continuidad o 3D). Corrige la Z del G-code punto a punto.
//   * Fiduciales: 3 o 4 agujeros de referencia medidos a ojo (finos) o con la
//     sonda 3D (anchos). Ajuste rígido (giro + desplazamiento) del G-code.
//   * Bordes: la sonda 3D mide el borde superior y el derecho de la placa;
//     sus rectas dan el giro y la esquina.
// Todas las coordenadas de las mediciones son de TRABAJO (G54) de la cara.
// La corrección se aplica al G-code final (calib::applyCorrections) solo si
// el usuario la activa en la pestaña CNC.
#pragma once

#include "../Diagnostics.h"
#include "../board/Fiducials.h"
#include "../board/Placement.h"
#include "../geometry/Geometry.h"

#include <string>
#include <vector>

namespace adza::calib {

/// Transformación rígida: real = R(ángulo)·nominal + t.
struct Rigid2D {
    double angleRad = 0, tx = 0, ty = 0;

    geo::Point apply(const geo::Point &p) const;
    double angleDeg() const;
    Rigid2D inverse() const;
};

// ---------------------------------------------------------------------------
// Mapa de alturas
// ---------------------------------------------------------------------------
struct HeightGrid {
    double x0 = 0, y0 = 0;          ///< primer punto (trabajo, mm)
    double dx = 1, dy = 1;          ///< separación entre puntos
    int nx = 0, ny = 0;
    std::vector<double> z;          ///< z[j·nx + i], Z de trabajo del cobre
    std::vector<char> valid;        ///< 0 = punto sin contacto (agujero…), rellenado
    /// Punto de referencia: donde el cero Z de la herramienta coincide con la
    /// superficie. La corrección es la altura relativa a ese punto.
    double refX = 0, refY = 0;

    bool measured() const { return nx >= 2 && ny >= 2 && z.size() == static_cast<size_t>(nx) * ny; }
    double at(int i, int j) const { return z[static_cast<size_t>(j) * nx + i]; }
    double x1() const { return x0 + dx * (nx - 1); }
    double y1() const { return y0 + dy * (ny - 1); }
    /// Altura interpolada (bilineal; fuera de la rejilla se usa el borde).
    double interpolate(double x, double y) const;
    /// Corrección de Z en (x, y): altura relativa al punto de referencia.
    double correction(double x, double y) const { return interpolate(x, y) - interpolate(refX, refY); }
    double minZ() const;
    double maxZ() const;
    int invalidCount() const;
    /// Rellena los puntos sin contacto con la media de sus vecinos válidos.
    void fillInvalid();
    /// ¿Cubre el rectángulo (con tolerancia)?
    bool covers(double minX, double minY, double maxX, double maxY, double tol = 0.5) const;
};

/// Rejilla de puntos del mapa de alturas (antes de medir).
struct GridSpec {
    double x0 = 0, y0 = 0, x1 = 100, y1 = 70;
    int nx = 5, ny = 4;
    double px(int i) const { return nx > 1 ? x0 + (x1 - x0) * i / (nx - 1) : x0; }
    double py(int j) const { return ny > 1 ? y0 + (y1 - y0) * j / (ny - 1) : y0; }
};

/// Agujero (taladro, fiducial, tramo de ranura) en coordenadas de trabajo.
struct HoleMark {
    double x = 0, y = 0, r = 0;
};

/// Puntos de la rejilla (índice j·nx + i) que caen sobre un agujero: a menos
/// de su radio + `clearance` (la punta o la bola de la sonda y un margen).
std::vector<int> gridHoleConflicts(const GridSpec &g, const std::vector<HoleMark> &holes, double clearance);

/// Busca la rejilla más parecida sin puntos sobre agujeros: más puntos en un
/// eje (hasta +6) y/o los límites movidos un poco (hasta `maxStretch` mm,
/// ensanchando o estrechando) sin salir de `limit`. Devuelve false si no la hay.
bool adjustGridAvoidingHoles(GridSpec &g, const std::vector<HoleMark> &holes, double clearance, const geo::BBox &limit,
                             double maxStretch = 3.0);

// ---------------------------------------------------------------------------
// Ajustes
// ---------------------------------------------------------------------------
struct RigidFit {
    bool ok = false;
    Rigid2D t;
    std::vector<double> residuals;  ///< por punto (mm)
    double rms = 0, maxResidual = 0;
    std::string message;
};

/// Ajuste rígido por mínimos cuadrados (Kabsch 2D) de `nominal` → `real`.
/// Hacen falta al menos 2 puntos (para calibrar se piden 3 o 4).
RigidFit fitRigid(const std::vector<geo::Point> &nominal, const std::vector<geo::Point> &real);

/// Recta ajustada (punto y dirección unitaria) por mínimos cuadrados totales.
struct Line2D {
    geo::Point p;
    double dx = 1, dy = 0;
    double rms = 0;                 ///< distancia media cuadrática de los puntos a la recta
};
Line2D fitLine(const std::vector<geo::Point> &pts);
bool intersect(const Line2D &a, const Line2D &b, geo::Point &out);

/// Circunferencia por 3 puntos.
bool circleFrom3(const geo::Point &a, const geo::Point &b, const geo::Point &c, geo::Point &center, double &radius);

// ---------------------------------------------------------------------------
// Fiduciales
// ---------------------------------------------------------------------------
struct FiducialMeasurement {
    bool measured = false;
    double x = 0, y = 0;            ///< centro real medido (trabajo)
    bool byProbe = false;           ///< sonda 3D (si no, a ojo)
    double diameter = 0;            ///< diámetro medido con la sonda (0 = a ojo)
};

/// Posiciones nominales (trabajo de la cara) de los fiduciales.
std::vector<geo::Point> nominalFiducials(const board::FiducialSet &f, const board::BoardSetup &b, board::MachiningSide side);

/// Dónde se espera encontrar el fiducial `index` con lo medido hasta ahora
/// (≥ 2 medidos: ajuste rígido; 1: desplazamiento; 0: la posición nominal).
geo::Point predictFiducial(const std::vector<geo::Point> &nominal, const std::vector<FiducialMeasurement> &m, size_t index);

// ---------------------------------------------------------------------------
// Bordes
// ---------------------------------------------------------------------------
struct EdgeSettings {
    double cornerX = 0, cornerY = 0;    ///< esquina inferior izquierda aproximada de la placa real (trabajo)
    double width = 100, height = 70;    ///< medidas de la placa (mm)
    int pointsPerEdge = 3;              ///< 2–6
    double step = 1.0;                  ///< avance de la búsqueda del borde (mm)
    double inset = 3.0;                 ///< se empieza tantos mm dentro del borde nominal
    double maxSearch = 12.0;            ///< se busca hasta tantos mm fuera del borde nominal
    double clearance = 2.0;             ///< altura de desplazamiento sobre la superficie
    /// No se sondea a menos de tanto de las esquinas (tornillos y piezas de
    /// sujeción): los puntos van por el centro de cada borde.
    double cornerClearance = 15.0;
    /// Al tocar el canto en Z, la sonda se aleja tanto (mm) antes de medir de lado: es la
    /// distancia de salida a la que se baja junto al borde en todos sus puntos. Debe ser al
    /// menos `edgeRequiredRetreat()` (radio + desviación esperada + 2 mm). 0 = automática
    /// (justo ese mínimo).
    double retreat = 0.0;
    /// Giro máximo esperado de la pieza respecto a los ejes (grados): da la desviación del
    /// canto entre el primer punto de un borde y el último.
    double maxAngleDeg = 1.0;
    /// Subida tras el contacto de la búsqueda rápida, antes de la medición precisa (mm).
    double retract = 1.0;
    /// Medir también el borde inferior y el izquierdo: la placa se centra entre
    /// los bordes opuestos (no depende de que mida exactamente lo indicado) y se
    /// obtiene su tamaño real. Más lento, más preciso; recomendable en doble cara.
    bool allEdges = false;
};

struct EdgeResult {
    bool measured = false;
    std::vector<geo::Point> top, right;     ///< puntos del borde superior y del derecho (trabajo)
    std::vector<geo::Point> bottom, left;   ///< con «allEdges»: borde inferior e izquierdo
    double angleTopDeg = 0, angleRightDeg = 0;
    double angleDeg = 0;                    ///< giro estimado de la placa
    double squarenessDeg = 0;               ///< diferencia entre los dos bordes (90° ideal → 0)
    double rmsTop = 0, rmsRight = 0, rmsBottom = 0, rmsLeft = 0;
    /// Con los cuatro bordes: tamaño real medido entre bordes opuestos (0 = sin medir).
    double measuredWidth = 0, measuredHeight = 0;
    bool fourEdges() const { return !top.empty() && !right.empty() && !bottom.empty() && !left.empty(); }
    geo::Point corner;                      ///< esquina superior derecha real
    geo::Point center;                      ///< centro real de la placa
    Rigid2D t;                              ///< nominal (placa en [0,W]×[0,H]) → real
};

/// Calcula giro, esquina y centro a partir de los puntos de los dos bordes.
EdgeResult solveEdges(const std::vector<geo::Point> &top, const std::vector<geo::Point> &right, double width,
                      double height, std::string *error = nullptr);
/// Con los bordes que haya (al menos uno horizontal y uno vertical): giro medio de
/// sus rectas; con dos opuestos, centro a medio camino entre ellos (el diseño queda
/// centrado en la placa real aunque mida algo distinto de lo indicado); con uno
/// solo, la placa se ancla a ese borde. Sirve también para el láser (inferior e
/// izquierdo, marcados a mano).
EdgeResult solveEdges(const std::vector<geo::Point> &top, const std::vector<geo::Point> &right,
                      const std::vector<geo::Point> &bottom, const std::vector<geo::Point> &left, double width,
                      double height, std::string *error = nullptr);

// ---------------------------------------------------------------------------
// Estado de calibración del proyecto
// ---------------------------------------------------------------------------
struct SideCalibration {
    HeightGrid heightMap;
    std::string heightMapDate, heightMapProbe;
    /// El mapa se recuperó del historial (no se midió en esta sesión).
    bool heightMapRecovered = false;
    std::vector<FiducialMeasurement> fiducials;
    RigidFit fiducialFit;
    std::string fiducialDate;
    EdgeSettings edgeSettings;
    EdgeResult edges;
    std::string edgeDate;
    /// Alineación propia del láser: bordes inferior e izquierdo marcados a mano con
    /// el haz (el láser suele estar desplazado del husillo). Si está medida, se
    /// aplica a los archivos de láser de esta cara en lugar de la alineación general.
    EdgeResult laserEdges;
    std::string laserEdgeDate;
};

enum class AlignMethod { None, Fiducials, Edges };

/// Qué correcciones se aplican al G-code (se eligen en la pestaña CNC).
struct CorrectionSettings {
    bool heightMap = false;
    AlignMethod align = AlignMethod::None;
    double segmentLength = 1.0;     ///< con el mapa: tramos de corte de como mucho tantos mm
    /// La placa se sujeta con ejes fijos a la cama (en agujeros simétricos de
    /// las esquinas): al voltearla queda con el mismo giro y desplazamiento, así
    /// que la alineación medida en una cara vale para la otra.
    bool shareAlignment = true;
};

struct ProjectCalibration {
    board::FiducialSet fiducials;
    SideCalibration sides[2];       ///< 0 = superior, 1 = inferior
    CorrectionSettings settings;

    SideCalibration &side(board::MachiningSide s) { return sides[s == board::MachiningSide::Top ? 0 : 1]; }
    const SideCalibration &side(board::MachiningSide s) const { return sides[s == board::MachiningSide::Top ? 0 : 1]; }
};

// ---------------------------------------------------------------------------
// Advertencias
// ---------------------------------------------------------------------------
enum class NoticeLevel { Info, Warning, Critical };
struct Notice {
    NoticeLevel level = NoticeLevel::Warning;
    std::string title, text;
};

/// Alineación vigente de una cara según el método elegido: la medida en esa
/// cara; si no la hay y se comparte, la de la otra cara (`fromOtherSide`).
/// Nulo si no hay ninguna medida.
const Rigid2D *alignmentFor(const ProjectCalibration &pc, board::MachiningSide side, bool *fromOtherSide = nullptr);

/// Un archivo del trabajo, para las comprobaciones.
struct JobArea {
    board::MachiningSide side = board::MachiningSide::Top;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool hasBounds = false;
};

/// Avisos antes de exportar o enviar: mapa de alturas desactivado (crítico),
/// activado sin medir, alineación sin medir, imprecisión de los fiduciales
/// finos, residuos grandes, mapa que no cubre el trabajo, etc.
std::vector<Notice> correctionNotices(const ProjectCalibration &pc, const std::vector<JobArea> &jobs);

const char *alignMethodName(AlignMethod m);

} // namespace adza::calib
