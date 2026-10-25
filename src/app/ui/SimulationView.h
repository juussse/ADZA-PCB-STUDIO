// SPDX-License-Identifier: MIT
// Vista de la simulación del G-code: planta (2D) o 3D en perspectiva.
//
// * La placa se dibuja como la real: núcleo de FR-4 claro y cobre en una o
//   en las dos caras (o la capa protectora si el trabajo usa el láser).
// * Arranque de material: un mapa de alturas por cara (sim::HeightMap) se
//   rebaja con la forma real de cada herramienta a medida que avanza la
//   reproducción; los archivos anteriores del trabajo ya aparecen mecanizados.
// * La placa es una imagen 2D sobre sus caras (rápido). Al acercarse, la zona
//   a la vista se vuelve a simular con celdas 2 o 4 veces más finas, para que
//   los cortes no se vean pixelados; de lejos se usa la imagen normal.
// * La herramienta es un sólido 3D minimalista y translúcido (Render3D, con
//   búfer de profundidad): la placa la tapa píxel a píxel.
// * Cámara estándar o siguiendo la herramienta (giros y desplazamientos
//   relativos a ella) y cubo de orientación para elegir la vista.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera
#include "Render3D.h"
#include "ReliefRender.h"
#include "board/BoardSetup.h"
#include "board/Placement.h"
#include "gcode/GcodeProgram.h"
#include "sim/MaterialSim.h"
#include "tools/Tool.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QImage>
#include <QRectF>
#include <QRegion>
#include <QWidget>

class QTimer;

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace adza::app {

/// Un archivo del trabajo para la simulación.
struct SimFile {
    std::shared_ptr<const gcode::Program> prog;
    tools::Tool tool;
    bool hasTool = false;
    board::MachiningSide side = board::MachiningSide::Top;
    /// G-code externo con varias herramientas: (línea desde la que vale, herramienta).
    std::vector<std::pair<int, tools::Tool>> toolsByLine;
};

/// Placa para el dibujo: material en coordenadas de trabajo (0..ancho × 0..alto).
struct SimBoard {
    double width = 100, height = 70, thickness = 1.6, copper = 0.035;
    bool copperOnTop = true;      ///< hay cobre en la cara que se mecaniza como «superior»
    bool copperOnBottom = true;   ///< hay cobre en la cara «inferior»
    board::FlipAxis flip = board::FlipAxis::AroundY;
    /// Modo Sender estándar: color del material (superficie y fondo de un corte hondo) en
    /// lugar del FR-4.
    bool customMaterial = false;
    QColor surface, deep;
};

class SimulationView : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Plan, ThreeD };
    enum class CameraMode { Standard, FollowTool };

    explicit SimulationView(QWidget *parent = nullptr);

    /// Trabajo completo y archivo actual (los anteriores se muestran ya mecanizados).
    void setJob(const std::vector<SimFile> &files, int current, const SimBoard &board);
    void setTime(double seconds);
    void setMode(Mode m);
    Mode mode() const { return mode_; }
    void setCameraMode(CameraMode m);
    CameraMode cameraMode() const { return camMode_; }
    void setZScale(double s);
    void setShowRapids(bool on);
    void setShowPaths(bool on);
    void setMaterialRemoval(bool on);
    /// Reproducción en curso (se usa para no rehacer el detalle a cada paso).
    void setInteractive(bool on)
    {
        interactive_ = on;
        update();
    }
    /// Modo «en vivo» (pestaña Control CNC): la herramienta está donde la dejó
    /// el envío del G-code (o los movimientos manuales), no en un instante de
    /// la simulación. Sin arranque de material; lo ya enviado se resalta.
    void setLive(bool on);
    /// Cara que se dibuja cuando no hay programa cargado.
    void setDefaultSide(board::MachiningSide s)
    {
        if (defaultSide_ != s) {
            defaultSide_ = s;
            rebuildBase();
            update();
        }
    }
    board::MachiningSide defaultSide() const { return defaultSide_; }
    bool isLive() const { return live_; }
    /// Nueva posición de la máquina. La herramienta no salta: se desliza desde donde
    /// estaba hasta la nueva en el tiempo que tardan en llegar las respuestas.
    void setLivePosition(const cam::Point3 &p, size_t completedMoves, bool spindleOn);
    const cam::Point3 &livePosition() const { return livePos_; }
    /// Capa extra (calibración): `map` pasa de X Y Z de trabajo a píxeles (en
    /// planta se ignora Z); `threeD` indica la vista 3D.
    using MapFn = std::function<bool(double, double, double, QPointF &)>;
    using Overlay = std::function<void(QPainter &, const MapFn &map, double pxPerMm, bool threeD)>;
    void setOverlay(Overlay o)
    {
        overlay_ = std::move(o);
        update();
    }
    /// Centra la vista en un punto (trabajo, mm) sin cambiar la escala: en planta lo lleva al
    /// centro y en 3D la cámara lo mira (p. ej. el punto donde falló una medición).
    void centerOn(double x, double y, double z);
    /// Dónde se dibuja en la vista un punto de trabajo (también para elegir puntos con el ratón).
    bool toScreen(double x, double y, double z, QPointF &out) const { return map(cam::Point3{x, y, z}, out); }
    /// Distancia de un punto de trabajo a la cámara (mm; en planta, 0).
    double cameraDistance(double x, double y, double z) const;
    bool threeD() const { return mode_ == Mode::ThreeD; }
    /// Clic sin arrastrar (izquierdo o derecho): si el manejador lo usa (devuelve true) no se hace
    /// nada más. Lo usa la vista previa de los puntos de la calibración.
    using ClickFn = std::function<bool(const QPointF &pos, Qt::MouseButton button)>;
    void setClickHandler(ClickFn f) { click_ = std::move(f); }
    /// Planta centrada en la herramienta a esta escala (px/mm); 0 = vista normal.
    void setToolZoom(double pxPerMm);
    double toolZoom() const { return toolZoom_; }
    /// Factor de detalle de la zona a la vista (1 = resolución normal; 2 o 4 = celdas más finas).
    int detailFactor() const { return detail_.valid ? detail_.k : 1; }
    bool materialRemoval() const { return removal_; }
    /// Material simple: solo un prisma translúcido con las medidas del material (sin textura, relieve
    /// ni detalle). Para la vista del Dispositivo, donde importan la herramienta y las trayectorias.
    void setSimpleStock(bool on);
    bool simpleStock() const { return simpleStock_; }

    /// Mapa de alturas de una cara (pruebas y diagnóstico).
    const sim::HeightMap &heightMap(board::MachiningSide s) const { return cur_[idx(s)]; }
    const OrbitCamera &camera() const { return cam_; }
    /// Orienta la cámara 3D (giro y elevación en grados).
    void setCameraAngles(double yawDeg, double pitchDeg)
    {
        cam_.yawDeg = yawDeg;
        cam_.pitchDeg = pitchDeg;
        userMoved_ = true;
        invalidateLines();
        scheduleDetail();
    }

    /// Esquina superior izquierda del cubo de orientación (3D): a la derecha de los botones superpuestos.
    void setViewCubeOrigin(const QPointF &p)
    {
        cubeOrigin_ = p;
        update();
    }
    /// Cubo de orientación: proporcional a la vista (entre 52 y 88 px).
    QRectF cubeArea() const
    {
        const double side = std::clamp(std::min(width(), height()) * 0.14, 52.0, 88.0);
        return QRectF(cubeOrigin_, QSizeF(side, side));
    }
    /// Espera a que termine el detalle fino que se está calculando en segundo plano (pruebas).
    void waitForDetail();

public slots:
    void fit();
    /// Pide, si hace falta, el detalle fino de la zona a la vista. Se calcula en otro
    /// hilo; mientras tanto se sigue viendo el anterior (o la imagen normal).
    void refreshDetail();

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    static int idx(board::MachiningSide s) { return s == board::MachiningSide::Top ? 0 : 1; }
    const gcode::Program *prog() const;
    const tools::Tool &tool() const;
    double mapZ(double z) const { return z < 0 ? z * zScale_ : z; }
    bool map(const cam::Point3 &p, QPointF &out) const;
    void invalidateLines();

    // Material
    void rebuildBase();
    /// Aplica los cortes hasta t_. Devuelve (opcional) la zona del mundo que cambió en la cara mecanizada.
    void advanceMaterial(QRectF *dirtyWorld = nullptr, int *dirtyFace = nullptr);
    void updateTexture(int side);
    QRgb cellColor(const sim::HeightMap &m, bool copper, int i, int j) const;
    /// Rellena la imagen con el color de las celdas [i0,i1]×[j0,j1] (rápido y en paralelo).
    void fillTexture(const sim::HeightMap &m, bool copper, QImage &img, int i0, int j0, int i1, int j1) const;
    bool faceCopper(int side) const { return side == 0 ? board_.copperOnTop : board_.copperOnBottom; }
    int currentSide() const;

    // Detalle fino de la zona a la vista
    struct Detail {
        bool valid = false;
        int face = 0;               ///< cara a la que pertenece (0 = superior)
        int k = 1;                  ///< celdas por celda normal (2 o 4)
        double x0 = 0, y0 = 0;      ///< origen en coordenadas de esa cara (mm)
        double w = 0, h = 0;        ///< tamaño (mm)
        sim::HeightMap map;         ///< alturas de la cara
        sim::HeightMap mirror;      ///< la misma zona vista desde la otra cara (taladros que la atraviesan)
        QImage tex;
        QRectF wanted;              ///< zona pedida la última vez (evita rehacerla en bucle)
    };
    bool wantedDetail(int &face, int &k, QRectF &region, QPointF &focus) const;
    void launchDetail(int face, int k, QRectF region, QRectF wanted);
    void detailFinished();
    void detailCut(int side, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &t);
    /// Igual que detailCut() pero sobre cualquier detalle (también desde otro hilo).
    static void detailCutInto(Detail &d, int side, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &t,
                              double baseCell, int baseNx, int baseNy, board::FlipAxis flip);
    void updateDetailTexture();
    void scheduleDetail();
    /// El detalle deja de valer (estado del material distinto): se descarta también el que se esté calculando.
    void dropDetail();

    // Dibujo
    void drawBoard(QPainter &p);
    void drawSimpleStock(QPainter &p);
    /// Trayectorias de los movimientos [from, to) que caen en `area` (coordenadas de la vista).
    void drawLines(QPainter &p, size_t from, size_t to, bool done, const QRectF &area) const;
    /// Estilo de cada movimiento (tipo y profundidad) para agrupar las líneas por color.
    void rebuildMoveStyles();
    /// Zona de la pantalla que ocupan la herramienta y los textos que cambian con ella.
    QRegion dynamicRegion(const cam::Point3 &pos) const;
    /// La vista cambia en cada paso (cámara que sigue a la herramienta).
    bool followsTool() const { return camMode_ == CameraMode::FollowTool || (toolZoom_ > 0 && mode_ == Mode::Plan); }
    /// Repinta solo lo que cambió desde el último fotograma (herramienta, textos y material cortado).
    void updateChanged(const QRectF &dirtyWorld, int dirtyFace);
    void drawToolPlan(QPainter &p, const cam::Point3 &pos, bool on);
    void drawTool3D(QPainter &p, const cam::Point3 &pos, bool on);
    void updateFollow(const cam::Point3 &pos);

    std::vector<SimFile> files_;
    int current_ = -1;
    SimBoard board_;
    bool jobUsesLaser_ = false;
    tools::Tool generic_;

    Mode mode_ = Mode::Plan;
    CameraMode camMode_ = CameraMode::Standard;
    double zScale_ = 10.0;
    bool showRapids_ = true, showPaths_ = true, removal_ = true;
    bool simpleStock_ = false;
    double t_ = 0;
    double maxDepth_ = 0.1;

    // Planta
    double scale_ = 4.0;
    QPointF origin_{60, 400};
    QPointF followOffsetPlan_;
    // 3D
    OrbitCamera cam_;
    double followDx_ = 0, followDy_ = 0, followDz_ = 0;
    bool userMoved_ = false;
    bool interactive_ = false;

    // Material: estado tras los archivos anteriores y estado actual
    std::array<sim::HeightMap, 2> base_, cur_;
    size_t cutUpTo_ = 0;          ///< movimientos del archivo actual ya aplicados por completo
    bool partialCut_ = false;     ///< el estado actual incluye un tramo parcial
    double lastCutT_ = 0;         ///< instante hasta el que se aplicó el corte
    double appliedT_ = -1;        ///< instante ya aplicado por completo (evita repetir el tramo parcial)
    cam::Point3 partialTo_{};     ///< final del tramo parcial
    std::array<QImage, 2> tex_, texSmall_;
    std::array<bool, 2> texSmallDirty_{true, true};
    Detail detail_;
    QTimer *detailTimer_ = nullptr;
    QFutureWatcher<std::shared_ptr<Detail>> *detailWatch_ = nullptr;
    quint64 detailGen_ = 0, detailLaunchGen_ = 0;   ///< se descarta un resultado de otra generación
    size_t detailSnapCut_ = 0;                      ///< movimientos aplicados cuando se lanzó el cálculo
    QRectF detailWanted_;
    bool detailAgain_ = false;                      ///< se pidió otro mientras se calculaba
    Render3D r3d_;
    ReliefRenderer relief_;     ///< relieve 3D de la pieza (vista 3D)
    bool reliefDrawn_ = false;  ///< en este fotograma se dibujó el relieve (su profundidad tapa la herramienta)
    struct ReliefKey {
        double yaw = 0, pitch = 0, dist = 0, tx = 0, ty = 0, tz = 0, fov = 0, zScale = 0;
        int w = 0, h = 0, side = -1;
        quint64 texVersion = 0;
        bool operator==(const ReliefKey &o) const
        {
            return yaw == o.yaw && pitch == o.pitch && dist == o.dist && tx == o.tx && ty == o.ty && tz == o.tz
                && fov == o.fov && zScale == o.zScale && w == o.w && h == o.h && side == o.side && texVersion == o.texVersion;
        }
    };
    ReliefKey reliefKey_;       ///< con qué se dibujó el relieve en caché
    quint64 texVersion_ = 0;    ///< sube cada vez que cambia la textura del material

    // Trayectorias en caché. En planta la imagen es más grande que la vista: al
    // desplazarla (o al seguir a la herramienta) se reutiliza hasta salirse del margen.
    QImage lines_, done_;
    QRect linesArea_;            ///< zona de la pantalla (en el momento de dibujarla) que cubre la imagen
    QPointF linesOrigin_;        ///< origen de la planta con el que se dibujó
    double linesScale_ = 0;
    size_t doneCount_ = 0;
    bool linesDirty_ = true;
    std::vector<uint8_t> moveStyle_;   ///< ver rebuildMoveStyles()
    QRegion lastDynamic_;              ///< herramienta y textos del último fotograma

    // En vivo
    bool live_ = false;
    board::MachiningSide defaultSide_ = board::MachiningSide::Top;
    cam::Point3 livePos_{};          ///< última posición recibida (destino de la animación)
    cam::Point3 liveFrom_{};         ///< desde dónde se desliza hacia livePos_
    QElapsedTimer liveClock_;
    qint64 liveAnimStart_ = 0;       ///< instante (ms) en que llegó livePos_
    qint64 liveLastArrival_ = 0;     ///< instante (ms) de la respuesta anterior
    double liveSpanMs_ = 120;        ///< duración del deslizamiento (≈ intervalo entre respuestas)
    bool liveHaveShown_ = false;
    QTimer *liveTimer_ = nullptr;
    cam::Point3 liveShown(qint64 now) const;   ///< posición dibujada en el instante `now`
    size_t liveCompleted_ = 0;
    bool liveOn_ = false;
    ClickFn click_;
    Overlay overlay_;
    double toolZoom_ = 0;
    QPointF cubeOrigin_{8, 8};

    enum class Drag { None, Pan, Orbit } drag_ = Drag::None;
    QPoint last_, pressAt_;
    bool cubePress_ = false;
};

} // namespace adza::app
