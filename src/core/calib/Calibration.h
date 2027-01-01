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

#include <array>
#include <memory>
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
/// Triangulación de Delaunay de puntos sueltos (Bowyer–Watson). Devuelve triángulos de índices
/// en sentido antihorario; nada si hay menos de 3 puntos no alineados.
std::vector<std::array<int, 3>> delaunay(const std::vector<geo::Point> &pts);

/// Malla de los puntos medidos de un mapa con puntos desactivados (ver HeightGrid::scattered).
struct ScatterMesh {
    std::vector<int> nodes;                         ///< índices de la rejilla que entran (activos y con contacto)
    std::vector<std::array<int, 3>> tris;           ///< triángulos (índices de la rejilla)
    std::vector<std::vector<int>> cells;            ///< por celda de la rejilla, triángulos que la tocan
    std::vector<std::array<int, 2>> hull;           ///< aristas del contorno (índices de la rejilla)
};

/// Superficie ajustada por mínimos cuadrados a los puntos medidos: plano o, con 6 puntos o más
/// (y bien repartidos), cuadrática. Para extrapolar el mapa fuera de lo medido.
struct SurfaceFit {
    bool ok = false, quadratic = false;
    double c[6] = {0, 0, 0, 0, 0, 0};   ///< 1, u, v, u², uv, v² con u = (x − cx)/s, v = (y − cy)/s
    double cx = 0, cy = 0, s = 1;
    double eval(double x, double y) const;
};

struct HeightGrid {
    double x0 = 0, y0 = 0;          ///< primer punto (trabajo, mm)
    double dx = 1, dy = 1;          ///< separación entre puntos
    int nx = 0, ny = 0;
    std::vector<double> z;          ///< z[j·nx + i], Z de trabajo del cobre
    std::vector<char> valid;        ///< 0 = punto sin contacto (agujero…), rellenado
    /// 0 = punto desactivado por el operador en la vista previa (no se midió). Vacío = todos.
    std::vector<char> active;
    /// Extender el mapa fuera de lo medido (mm): allí la altura sigue la superficie ajustada a
    /// los puntos medidos (SurfaceFit), con una transición suave desde el borde. 0 = sin extender
    /// (fuera, la altura del borde). Se limita a maxExtension().
    double extend = 0;
    /// Límite de la extensión: min(20 mm, 25 % del lado menor de lo medido).
    double maxExtension() const;
    double effectiveExtension() const;
    /// ¿Está (x, y) dentro de lo medido (la rejilla o, con puntos desactivados, la envolvente de
    /// los medidos)? ¿En la zona extrapolada (fuera de lo medido, a menos de la extensión)?
    bool inMeasured(double x, double y) const;
    bool inExtrapolated(double x, double y) const;
    /// Contorno de lo medido y zona extrapolada (anillo entre lo medido y lo medido + extensión).
    geo::Path measuredOutline() const;
    geo::Paths extrapolatedZone() const;
    /// Ajuste a los puntos medidos (se calcula al pedirlo).
    const SurfaceFit &surfaceFit() const;
    /// Olvida la triangulación y el ajuste en caché (tras cambiar alturas o puntos a mano).
    void resetCaches() const
    {
        meshCache.reset();
        fitCache.reset();
    }
    /// Punto de referencia: donde el cero Z de la herramienta coincide con la
    /// superficie. La corrección es la altura relativa a ese punto.
    double refX = 0, refY = 0;

    bool measured() const { return nx >= 2 && ny >= 2 && z.size() == static_cast<size_t>(nx) * ny; }
    /// La medición se interrumpió (cancelada, error de GRBL…): las alturas no son de fiar.
    bool incomplete = false;
    /// Medido en la máquina simulada: la superficie es inventada y nunca corrige un trabajo real.
    bool simulated = false;
    /// ¿Se puede usar para corregir la Z? measured() y además: completo, no simulado, separación
    /// finita y positiva, tamaños coherentes, todas las alturas y la referencia finitas, desnivel
    /// razonable (< 3 mm) y, con puntos desactivados, una triangulación válida. `why`: el motivo.
    bool usable(std::string *why = nullptr, bool allowSimulated = false) const;
    double at(int i, int j) const { return z[static_cast<size_t>(j) * nx + i]; }
    double x1() const { return x0 + dx * (nx - 1); }
    double y1() const { return y0 + dy * (ny - 1); }
    /// Altura interpolada: bilineal en la rejilla (fuera de ella, el borde) o, con puntos
    /// desactivados, lineal en la triangulación de los medidos (fuera de ella, el contorno).
    double interpolate(double x, double y) const;
    /// ¿Hay puntos desactivados? Entonces la altura sale de la triangulación de los puntos
    /// activos medidos, no de la rejilla completa.
    bool scattered() const;
    bool isActive(int k) const { return active.empty() || active[static_cast<size_t>(k)] != 0; }
    /// Prepara la triangulación (tras medir o abrir) y pone en los puntos que no entran la altura
    /// interpolada (para dibujarlos). Sin puntos desactivados no hace nada.
    void prepareScattered();
    /// Malla en uso (nula sin puntos desactivados). Se calcula al pedirla si hace falta.
    const ScatterMesh *mesh() const;
    /// Corrección de Z en (x, y): altura relativa al punto de referencia.
    double correction(double x, double y) const { return interpolate(x, y) - interpolate(refX, refY); }
    double minZ() const;
    double maxZ() const;
    int invalidCount() const;
    /// Rellena los puntos sin contacto con la media de sus vecinos válidos.
    void fillInvalid();
    /// ¿Cubre el rectángulo (con tolerancia)?
    bool covers(double minX, double minY, double maxX, double maxY, double tol = 0.5) const;

    /// Caché de la triangulación (compartida entre copias: solo depende de qué puntos entran).
    mutable std::shared_ptr<const ScatterMesh> meshCache;
    mutable std::shared_ptr<const SurfaceFit> fitCache;

private:
    double interpolateMesh(const ScatterMesh &m, double x, double y) const;
    /// Punto de lo medido más cercano a (x, y) y su altura. Devuelve true si (x, y) está dentro.
    bool nearestMeasured(double x, double y, double &qx, double &qy, double &qz) const;
    /// Nodos que entran en el ajuste y en la malla (activos y con contacto).
    std::vector<int> usedNodes() const;
};

/// Rejilla de puntos del mapa de alturas (antes de medir).
struct GridSpec {
    double x0 = 0, y0 = 0, x1 = 100, y1 = 70;
    int nx = 5, ny = 4;
    double px(int i) const { return nx > 1 ? x0 + (x1 - x0) * i / (nx - 1) : x0; }
    double py(int j) const { return ny > 1 ? y0 + (y1 - y0) * j / (ny - 1) : y0; }
};

/// Tramo de corte del G-code (trabajo) con el radio de su herramienta.
struct CutSegment {
    double ax = 0, ay = 0, bx = 0, by = 0, r = 0;
};
/// Distancia de (x, y) al tramo menos nada (al eje del tramo).
double distanceToSegment(const CutSegment &s, double x, double y);

struct NearCutsResult {
    int deactivated = 0;              ///< puntos activos apagados por estar lejos de los cortes
    int reactivated = 0;              ///< vueltos a encender para cubrir extremos de cortes
    std::vector<geo::Point> uncovered;   ///< extremos de cortes que siguen sin cubrir (fuera de la rejilla)
};
/// «Desactivar los que no están sobre el G-code»: apaga los puntos activos de la rejilla a más
/// de r + `margin` de cualquier tramo de corte. Después comprueba que todos los extremos de los
/// tramos quedan dentro de la envolvente (triangulación) de los activos y, si alguno no, enciende
/// las esquinas de su celda (lo mínimo que lo cubre) o, si no se puede, el punto apagado más
/// cercano. Nunca enciende los de `keepOff` (1 = debe seguir apagado, p. ej. los desactivados por
/// caer en un corte; vacío = ninguno). Los extremos que no se pueden cubrir (fuera de la rejilla)
/// quedan en `uncovered`. `mask` vacío = todos activos.
NearCutsResult keepPointsNearCuts(const GridSpec &g, std::vector<char> &mask, const std::vector<CutSegment> &cuts,
                                  double margin, const std::vector<char> &keepOff = {});

/// Motivo por el que no se puede medir el mapa con estos puntos activos (vacío = se puede):
/// hacen falta al menos 3 activos y no alineados (un plano). `active` vacío = todos.
std::string heightSelectionProblem(const GridSpec &g, const std::vector<char> &active);

/// Puntos desactivados por el operador en la vista previa, guardados con el proyecto. Valen para
/// la disposición con la que se eligieron (`a` × `b`: puntos de la rejilla en X e Y, o puntos por
/// borde y número de bordes); si cambia, todos vuelven a estar activos.
struct PointSelection {
    int a = 0, b = 0;
    std::vector<int> off;
    /// Máscara de `count` puntos (1 = activo) para la disposición `a` × `b`.
    std::vector<char> mask(int a, int b, int count) const;
    static PointSelection fromMask(int a, int b, const std::vector<char> &mask);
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
    /// No se sondea a menos de tanto de las esquinas. Los puntos se reparten por todo el borde
    /// (las esquinas no se omiten): los que caen sobre una sujeción se desactivan en la vista
    /// previa. Como mínimo hace falta sitio para buscar el canto sin tocar el borde contiguo.
    double cornerClearance = 5.0;
    /// Al tocar el canto en Z, la sonda se aleja tanto (mm) antes de medir de lado: es la
    /// distancia de salida a la que se baja junto al borde en todos sus puntos. Debe ser al
    /// menos `edgeRequiredRetreat()` (radio + desviación esperada + 2 mm). 0 = automática
    /// (justo ese mínimo).
    double retreat = 0.0;
    /// Giro máximo esperado de la pieza respecto a los ejes (grados): da la desviación del
    /// canto entre el primer punto de un borde y el último.
    double maxAngleDeg = 1.0;
    /// Solo el borde inferior y el izquierdo (la esquina inferior izquierda = X0 Y0): primera
    /// colocación del corte por secciones. Con esto, `allEdges` no cuenta.
    bool bottomLeft = false;
    /// Puntos activos (1) de la vista previa, por borde medido en su orden (superior, derecho y,
    /// con los cuatro, inferior e izquierdo; con `bottomLeft`, inferior e izquierdo): n por borde.
    /// Vacío = todos.
    std::vector<char> active;
    /// Tramo y puntos propios de un borde (0 superior, 1 derecho, 2 inferior, 3 izquierdo): mm
    /// desde la esquina inferior izquierda de la placa a lo largo del borde (los horizontales en
    /// X, los verticales en Y). Con `points` = 0, los de siempre: `pointsPerEdge` repartidos entre
    /// `cornerClearance` y el otro extremo menos `cornerClearance`. Para no medir donde hay
    /// sujeciones.
    struct Span {
        double from = 0, to = 0;
        int points = 0;
    };
    Span spans[4];
    /// Bordes que se miden, en orden (0 superior, 1 derecho, 2 inferior, 3 izquierdo).
    std::vector<int> edgeList() const
    {
        if (bottomLeft)
            return {2, 3};
        if (allEdges)
            return {0, 1, 2, 3};
        return {0, 1};
    }
    /// Subida tras el contacto de la búsqueda rápida, antes de la medición precisa (mm).
    double retract = 1.0;
    /// Medir también el borde inferior y el izquierdo: la placa se centra entre
    /// los bordes opuestos (no depende de que mida exactamente lo indicado) y se
    /// obtiene su tamaño real. Más lento, más preciso; recomendable en doble cara.
    bool allEdges = false;
};

/// Puntos de un borde (los de su tramo, o `pointsPerEdge`) y su tramo [a, b] en coordenadas de
/// trabajo a lo largo del borde (X en los horizontales, Y en los verticales).
int edgePointCount(const EdgeSettings &s, int edge);
void edgeRange(const EdgeSettings &s, int edge, double &a, double &b);
/// Índice en `EdgeSettings::active` del primer punto del borde que va en la posición `pos` de edgeList().
int edgeFirstIndex(const EdgeSettings &s, int pos);
/// Puntos previstos de los bordes (sobre el canto nominal), en el orden de `EdgeSettings::active`.
std::vector<geo::Point> edgePlanPoints(const EdgeSettings &s);
/// Motivo por el que no se pueden medir los bordes con estos puntos activos (vacío = se puede):
/// al menos 2 activos por borde.
std::string edgeSelectionProblem(const EdgeSettings &s);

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
    /// Corte por secciones: sección (colocación) en la que se midió el mapa (−1 = ninguna o sin
    /// secciones) y cero XY de trabajo (G54, mm de máquina) de entonces. Fuera de esa colocación
    /// el mapa no corresponde a la placa y no se aplica a la sección.
    int heightMapSection = -1;
    double heightMapWcoX = 0, heightMapWcoY = 0;
    bool heightMapWcoKnown = false;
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
    /// Puntos desactivados en la vista previa: del mapa de alturas (`a` × `b` = nx × ny) y de
    /// los bordes (`a` = puntos por borde, `b` = número de bordes).
    PointSelection heightSelection, edgeSelection;
};

// ---------------------------------------------------------------------------
// Corte por secciones (ver Sections.h)
// ---------------------------------------------------------------------------
/// Una colocación de la placa en la máquina.
struct Section {
    double x0 = 0, y0 = 0, w = 280, h = 180;   ///< rectángulo de la placa (mm)
    std::vector<FiducialMeasurement> fiducials; ///< medidos en esta colocación (trabajo)
    RigidFit fit;                               ///< placa → trabajo de esta colocación
    /// De dónde viene `fit`: "fiduciales", "bordes 1a" o "reutilizada (…)".
    std::string fitSource;
    /// Desfase de trabajo (G54, mm de máquina) cuando se obtuvo `fit`: si cambia, el ajuste ya no vale.
    double wcoX = 0, wcoY = 0;
    bool wcoKnown = false;
    bool cut = false;                           ///< ya se cortó entera
    bool contains(const geo::BBox &b) const
    {
        return b.minX >= x0 - 1e-9 && b.minY >= y0 - 1e-9 && b.maxX <= x0 + w + 1e-9 && b.maxY <= y0 + h + 1e-9;
    }
};

struct SectionPlan {
    bool enabled = false;
    double sectionW = 280, sectionH = 180;       ///< tamaño de cada sección
    double fiducialDiameter = 6;                 ///< agujeros para la sonda 3D (o taladros finos para el láser)
    /// Cómo se registran los fiduciales en cada colocación: con la sonda 3D (agujeros anchos) o
    /// marcándolos a mano con el puntero láser (taladros finos y pasantes: el operador centra el haz
    /// en el agujero y confirma). Las marcas del láser se guardan en el marco del husillo (posición +
    /// desfase láser↔husillo del perfil), igual que las de la sonda.
    enum class FiducialKind { Probe, LaserMark };
    FiducialKind fiducialKind = FiducialKind::Probe;
    std::vector<geo::Point> fiducials;           ///< tres, en la placa
    std::vector<Section> sections;               ///< en el orden en que se cortan
    /// Traslape en los puntos donde una trayectoria se parte entre dos secciones (mm): el trozo
    /// que empieza en el corte repasa tanto del anterior, para que la unión no deje marca. 0 = no.
    double overlap = 0.5;
    std::vector<char> done;                      ///< por trozo (ver Sections.h): ya cortado
    /// Firma de los programas, las secciones y los fiduciales a los que se refiere `done` (los
    /// trozos dependen de los tres)
    std::string programKey;
    /// Primera colocación: tramo de cada cara que se mide (mm desde la esquina; `to` = 0: hasta
    /// donde alcanza la máquina, recorrido − 10 mm, o el largo de la placa) y sus puntos; puntos
    /// desactivados en la vista previa (a = puntos de la inferior, b = de la izquierda).
    EdgeSettings::Span firstBottom{5.0, 0.0, 3}, firstLeft{5.0, 0.0, 3};
    PointSelection firstEdgeSelection;
    /// Primera colocación: bordes inferior e izquierdo (escuadrados) y esquina = X0 Y0.
    EdgeResult firstEdges;
    double firstWcoX = 0, firstWcoY = 0;         ///< desfase de trabajo al medir los bordes
    bool firstWcoKnown = false;
    /// Última alineación medida (bordes de 1a o fiduciales de una sección), para reutilizarla si
    /// la placa no se movió: el ajuste, de dónde viene y el desfase de trabajo de entonces.
    RigidFit lastFit;
    std::string lastFitSource;
    double lastWcoX = 0, lastWcoY = 0;
    bool lastWcoKnown = false;
    /// Última medición de fiduciales: la sección en la que se guardó (−1 = ninguna, p. ej. si la
    /// última alineación es la de 1a), sus medidas y cómo estaba esa sección antes de medirla.
    /// Sirve para pasarla a otra sección si se midió con la equivocada elegida (las medidas son
    /// de la placa: valen para cualquier sección en esa colocación) sin perder nada.
    int lastFitSection = -1;
    std::vector<FiducialMeasurement> lastFiducials;
    Section lastFitPrevious;
    std::string firstEdgesDate;
    bool fiducialsDrilled = false;
    /// Se taladraron sin medir los bordes (1a), con la colocación nominal: la esquina inferior
    /// izquierda de la placa en X0 Y0 y sin giro. Quedan donde cayeron respecto a la placa real.
    bool fiducialsDrilledNominal = false;
    /// Al medir los fiduciales, el centro de la bola baja tantos mm bajo la superficie para tocar la
    /// pared (y el taladrado es de esto + el radio de la bola + 1 mm).
    double wallContact = 1.2;
    /// Profundidad del taladrado de los fiduciales (mm); 0 = automática (wallContact + radio de la
    /// bola + 1 mm).
    double drillDepth = 0;
    /// Orden de los programas dentro de cada sección: seguir con la última herramienta (la sección
    /// empieza con el programa y la herramienta con que acabó la última cortada) o el de importación.
    enum class ProgramOrder { ContinueLastTool, ImportOrder };
    ProgramOrder programOrder = ProgramOrder::ContinueLastTool;
    /// Programas (por nombre) que no se mezclan: se cortan enteros en todas las secciones antes que
    /// los demás (p. ej. todos los taladros primero).
    std::vector<std::string> noMixPrograms;
    /// Estrategia del plan de corte: todo lo de una sección y luego la siguiente, o cada operación
    /// en todas las secciones antes de la siguiente (menos cambios de herramienta, más colocaciones).
    enum class Strategy { BySection, ByOperation };
    Strategy strategy = Strategy::BySection;
    /// Orden a mano de los pasos del plan (sus claves, ver cutPlanSteps); vacío = automático.
    std::vector<std::string> manualOrder;
    /// Lo último que se cortó (programa y Ø de su herramienta; −1 = nada todavía).
    int lastCutProgram = -1;
    double lastCutTool = 0;
};

/// Lo del plan de secciones que depende de la máquina con que se hizo: lo cortado y lo medido. En
/// un ensayo con la máquina simulada se guarda aparte y no se mezcla con lo real.
struct SectionShopState {
    struct PerSection {
        bool cut = false;
        std::vector<FiducialMeasurement> fiducials;
        RigidFit fit;
        std::string fitSource;
        double wcoX = 0, wcoY = 0;
        bool wcoKnown = false;
    };
    std::vector<char> done;
    std::string programKey;
    std::vector<PerSection> sections;
    EdgeResult firstEdges;
    std::string firstEdgesDate;
    double firstWcoX = 0, firstWcoY = 0;
    bool firstWcoKnown = false;
    RigidFit lastFit;
    std::string lastFitSource;
    double lastWcoX = 0, lastWcoY = 0;
    bool lastWcoKnown = false;
    int lastFitSection = -1;
    std::vector<FiducialMeasurement> lastFiducials;
    Section lastFitPrevious;
    bool fiducialsDrilled = false, fiducialsDrilledNominal = false;
    int lastCutProgram = -1;
    double lastCutTool = 0;
};
SectionShopState extractShopState(const SectionPlan &p);
/// Pone `s` en el plan (las secciones que haya; las que no estén en `s`, sin nada hecho ni medido).
void applyShopState(SectionPlan &p, const SectionShopState &s);
/// Olvidar lo cortado (`section` < 0: de todas) o las mediciones (alineaciones; con todas, también
/// 1a, la última medición y «taladrados»).
void forgetCut(SectionPlan &p, int section);
void forgetMeasurements(SectionPlan &p, int section);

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
    SectionPlan sections;           ///< modo estándar: placa más grande que la máquina, por secciones
    /// Solo en un ensayo con la máquina simulada (no se guarda): admite mapas medidos allí.
    bool allowSimulatedMaps = false;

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
    /// Extremos de los tramos de corte (para ver si cortan en la zona extrapolada del mapa).
    /// Vacío: se usan las esquinas de la caja.
    std::vector<geo::Point> cutPoints;
};

/// Avisos antes de exportar o enviar: mapa de alturas desactivado (crítico),
/// activado sin medir, alineación sin medir, imprecisión de los fiduciales
/// finos, residuos grandes, mapa que no cubre el trabajo, etc.
std::vector<Notice> correctionNotices(const ProjectCalibration &pc, const std::vector<JobArea> &jobs);

const char *alignMethodName(AlignMethod m);

} // namespace adza::calib
