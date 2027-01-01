// SPDX-License-Identifier: MIT
// Visor 2D de capas. El modelo está en mm con Y hacia arriba; la inversión
// de Y se hace aquí, en la transformación de pantalla.
#pragma once

#include "ViewerTiles.h"
#include "calib/Calibration.h"
#include "gcode/GcodeProgram.h"
#include "machine/MachineProfile.h"
#include "board/WorkMaterial.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QPainterPath>
#include <QPointF>
#include <QRectF>
#include <QSet>
#include <QThreadPool>
#include <QTransform>
#include <QWidget>
#include <QPixmap>
#include <QMargins>
class QVariantAnimation;

#include <atomic>
#include <memory>
#include <vector>

namespace adza::app {

/// Color del material base según su tipo (modo Sender estándar), en 2D y en 3D.
QColor materialColor(board::MaterialType t);


class ProjectModel;
struct ToolpathGraphics;

class PcbViewer : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Pan, Measure };
    /// Cara desde la que se mira. La vista inferior es un espejo horizontal
    /// de pantalla (la placa vista desde abajo); no altera el modelo ni define
    /// el eje físico de volteo, que se configura en la placa.
    enum class ViewSide { Top, Bottom };

    explicit PcbViewer(ProjectModel *model, QWidget *parent = nullptr);
    ~PcbViewer() override;
    /// Espera a que la vista esté dibujada del todo (capturas y pruebas).
    void waitForRender();
    /// Parte de la vista (0–1) ya dibujada nítida a la escala actual (diagnóstico).
    double sharpFraction() const;

    void setMachine(const machine::MachineProfile &m);
    /// Modo Sender estándar: programas G-code que se dibujan sobre el material (los
    /// cortes que salen del material, en rojo).
    void setStandardPrograms(std::vector<std::shared_ptr<const gcode::Program>> programs);
    /// Lengüetas de los programas (marcas en el visor).
    void setStandardTabs(std::vector<geo::Point> tabs, double size);
    /// Corte por secciones: estado de cada movimiento de cada programa (0 normal, 1 hecho en
    /// gris, 2 no cabe en ninguna sección en violeta, 3 de la sección elegida, 4 apartado por un
    /// fiducial en naranja) y la sección elegida (se dibuja resaltada).
    void setStandardMoveStates(std::vector<std::vector<char>> states);
    void setSelectedSection(int index);
    int selectedSection() const { return selectedSection_; }
    /// Colocar los fiduciales con el cursor: cada clic pone el siguiente (1, 2 y 3).
    void setPlacingFiducials(bool on);
    bool placingFiducials() const { return placing_ >= 0; }
    /// Veces que se dibujaron las trayectorias del modo estándar en el hilo de la interfaz y en
    /// otro hilo (pruebas: al arrastrar o hacer zoom no se dibujan en el de la interfaz).
    int standardRenders(bool background) const { return background ? stdAsyncRenders_ : stdSyncRenders_; }
    bool standardRenderRunning() const { return stdRender_.isRunning(); }
    /// Diagnóstico del arrastre en modo estándar: franjas dibujadas al instante (con poco detalle)
    /// porque la vista salió de la imagen en caché, tiempo de la última y de la más lenta (ms),
    /// dibujos en segundo plano cancelados y parte de la vista (0–1) que en el último fotograma
    /// no cubría ni la imagen en caché ni la franja (debe ser siempre 0).
    struct StandardDragStats {
        int strips = 0;
        double lastStripMs = 0, maxStripMs = 0;
        int canceled = 0;
        double uncovered = 0;
        double cachedFraction = 1;   ///< parte de la vista cubierta por la imagen en caché
        double lastBackgroundMs = 0; ///< último dibujo completo (vista + margen) en otro hilo
        double lastSyncMs = 0;       ///< último dibujo en el acto (solo la parte visible)
    };
    StandardDragStats standardDragStats() const { return stdStats_; }
    void resetStandardDragStats() { stdStats_ = StandardDragStats{}; }
    /// Margen de la imagen en caché a cada lado, como fracción del lado de la vista.
    static constexpr double kStdMargin = 0.5;
    void setShowGrid(bool on);
    void setShowMachineArea(bool on);
    void setTool(Tool t);
    void setViewSide(ViewSide s);
    /// Transición animada al cambiar de cara (giro de la placa); se desactiva en las pruebas.
    static void setAnimationsEnabled(bool on);
    static bool animationsEnabled();
    bool isFlipping() const { return flipT_ >= 0; }
    /// Márgenes que «Ajustar» deja libres (p. ej. la ventana flotante de la derecha).
    void setFitInsets(const QMargins &m)
    {
        if (fitInsets_ == m) return;
        fitInsets_ = m;
        if (fittedOnce_ && !userView_) fitToContent();
    }
    double gridStep() const { return gridStep_; }
    /// Trayectorias de las operaciones
    void setShowOperations(bool on);
    void setSelectedOperation(int index);
    /// Resalta en el color de acento lo elegido en el navegador (cajas en mm del mundo). Con
    /// `layer` ≥ 0 se ilumina la geometría de esa capa en vez de dibujar su caja.
    void setHighlight(const QList<QRectF> &worldRects, int layer = -1);
    int highlightedLayer() const { return highlightLayer_; }
    /// Caja (mm, ya colocada) del programa G-code `i` del modo estándar; nula si no hay.
    QRectF programBounds(int i) const;
    QList<QRectF> highlight() const { return highlight_; }
    /// Esc: cancela lo que esté a medias (una medición o la colocación de fiduciales).
    /// Devuelve false si no había nada que cancelar.
    bool cancelAction();
    void setOnlySelectedOperation(bool on);
    void setShowToolWidth(bool on);
    /// Factor de opacidad de las capas (p. ej. 0.45 para resaltar trayectorias).
    void setLayerDimming(double factor);
    ViewSide viewSide() const { return side_; }
    Tool tool() const { return tool_; }

    /// Escala actual (píxeles por mm).
    double scale() const { return scale_; }
    QTransform worldToScreen() const;
    QPointF toWorld(const QPointF &screen) const;

public slots:
    void fitToContent();
    void zoomBy(double factor);

signals:
    void viewSideChanged(ViewSide side);
    void cursorMoved(const QPointF &worldMm);
    void cursorLeft();
    void measurementChanged(const QString &text);
    /// Corte por secciones: se eligió (o se empezó a mover) una sección; terminó la colocación de
    /// los fiduciales con el cursor.
    void sectionClicked(int index);
    void placingFinished();
    /// Modo estándar: se arrastró el programa `index` (Mayús + arrastrar) tanto en X e Y (mm).
    void programDragged(int index, double dx, double dy);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;

private:
    void drawGrid(QPainter &p);
    void drawMachineArea(QPainter &p);
    void drawStock(QPainter &p);
    /// Modo Sender estándar: el material base con su origen y sus medidas.
    void drawWorkMaterial(QPainter &p);
    /// Corte por secciones: rectángulos de las secciones y fiduciales.
    void drawSections(QPainter &p);
    const calib::SectionPlan &shownPlan() const;
    /// Elementos del plan bajo el cursor (−1 = ninguno).
    int fiducialAt(const QPointF &screen) const;
    int sectionAt(const QPointF &screen) const;
    double mirror() const { return side_ == ViewSide::Bottom ? -1.0 : 1.0; }
    void drawMeasurement(QPainter &p);
    void drawOverlay(QPainter &p);
    void zoomAt(const QPointF &screen, double factor);
    /// Cambió lo que se dibuja (capas, trayectorias, selección): se recompone la escena.
    void invalidateScene();
    /// Cambió solo la vista (desplazar, ampliar): los mosaicos ya hechos siguen valiendo.
    void viewChanged();
    QString measurementText() const;

    // --- Dibujo por mosaicos (ver ViewerTiles.h) ---------------------------------
    struct TileKey {
        double scale;     ///< píxeles de dispositivo por mm
        int mirror;       ///< 1 vista superior, −1 inferior
        int tx, ty;
        bool operator==(const TileKey &o) const
        {
            return scale == o.scale && mirror == o.mirror && tx == o.tx && ty == o.ty;
        }
        friend size_t qHash(const TileKey &k, size_t seed = 0)
        {
            return qHashMulti(seed, k.scale, k.mirror, k.tx, k.ty);
        }
    };
    struct Tile {
        QImage img;          ///< nula = mosaico vacío (fuera de la geometría)
        quint64 gen = 0;     ///< generación de la escena con la que se dibujó
        quint64 used = 0;
    };
    struct LayerCache {
        QPainterPath fill, hair;
        std::shared_ptr<const tiles::LayerGeom> g;
    };
    struct OpCache {
        std::weak_ptr<const ToolpathGraphics> src;
        std::shared_ptr<const tiles::OpGeom> g;
    };
    struct GeomBuild {
        std::vector<LayerCache> layers;
        std::vector<OpCache> ops;
    };
    /// Escena con la geometría en caché; si falta alguna, se calcula en otro hilo y se recompone.
    void composeScene();
    void geometryBuilt();
    void paintTiles(QPainter &p);
    void requestTiles(const QList<TileKey> &wanted);
    void tileReady(const TileKey &k, quint64 gen, const QImage &img, bool skipped);
    void requestOverview();
    void evictTiles();

    ProjectModel *model_;
    machine::MachineProfile machine_;
    bool hasMachine_ = false;
    // Modo Sender estándar: trayectorias del programa (coordenadas de trabajo)
    void rebuildStandardPaths();
    /// Dibuja en el acto (hilo de la interfaz) la parte visible de las trayectorias en `stdCache_`;
    /// el margen alrededor lo completa después otro hilo.
    void renderStandardCache();
    /// Pide en otro hilo la imagen de las trayectorias (vista actual + margen); cancela la anterior
    /// si ya no sirve para la vista actual.
    void requestStandardRender();
    void standardRenderFinished();
    /// Trayectorias del modo estándar en el visor: imagen en caché movida/escalada y, donde no
    /// llega, una franja dibujada al instante con poco detalle.
    void paintStandardPrograms(QPainter &p);
    /// De la vista (píxeles lógicos) a la imagen en caché: la vista más el margen a cada lado.
    QTransform standardCacheTransform() const;
    QSize standardCacheSize() const;
    std::vector<std::shared_ptr<const gcode::Program>> stdPrograms_;
    std::vector<std::vector<char>> stdMoveStates_;
    int selectedSection_ = -1;
    // Arrastrar una sección o un fiducial, colocar fiduciales con el cursor
    int placing_ = -1;              ///< siguiente fiducial que se coloca (−1 = no)
    int dragSection_ = -1, dragFiducial_ = -1;
    int dragProgram_ = -1;          ///< programa G-code que se arrastra (Mayús + arrastrar)
    std::vector<geo::Point> stdTabs_;
    double stdTabSize_ = 5;
    QPointF dragProgDelta_;
    /// Programa bajo el punto (mm): el de menor caja que lo contiene (−1 = ninguno).
    int programAt(const QPointF &world) const;
    void drawProgramDrag(QPainter &p);
    QPointF dragStart_, dragOrigin_;
    calib::SectionPlan dragPlan_;
    /// Trayectorias como polilíneas, por tipo (rápido, avance, fuera del material) y nivel de
    /// detalle: el nivel k quita los puntos a menos de kStdLodTol[k] mm del anterior. Un programa
    /// de arcos pequeños tiene cientos de miles de tramos de 0,1 mm; a 4 px/mm basta una fracción.
    /// Inmutables una vez hechas: el hilo que dibuja guarda su propia referencia.
    static constexpr int kStdLods = 5;
    /// Tipos de tramo: 0 rápido, 1 avance, 2 fuera del material y, con secciones, 3 hecho,
    /// 4 sin sección, 5 de la sección elegida, 6 apartado por un fiducial.
    static constexpr int kStdKinds = 7;
    struct StdPaths {
        std::vector<QPolygonF> lines[kStdKinds][kStdLods];
        size_t points[kStdLods] = {};
    };
    /// Nivel de detalle cuyo error queda por debajo de `maxErrorPx` píxeles a la escala dada.
    static int standardLod(double scale, double maxErrorPx);
    /// Dibuja las trayectorias con el nivel `lod` en `p` (ya con la transformación del mundo),
    /// solo las que tocan `visibleWorld`. Devuelve false si se canceló (`cancel` ≠ `serial`).
    static bool drawStandardPaths(QPainter &p, const StdPaths &paths, int lod, const QRectF &visibleWorld, bool fast,
                                  const std::atomic<quint64> *cancel = nullptr, quint64 serial = 0);
    /// Imagen de `size` (lógico) con las trayectorias vistas con `xf`; con `clip`, solo esa zona de
    /// la imagen. Nula si se canceló.
    static QImage renderStandardImage(const StdPaths &paths, const QTransform &xf, QSize size, qreal dpr, double scale,
                                      const QRectF &clip = QRectF(), const std::atomic<quint64> *cancel = nullptr,
                                      quint64 serial = 0);
    std::shared_ptr<const StdPaths> stdPaths_;
    quint64 stdSerial_ = 0;     ///< cambia con cada versión de las trayectorias
    QRectF stdBounds_;
    QImage stdCache_;           ///< trayectorias ya dibujadas: la vista `stdCacheXf_` más el margen
    QTransform stdCacheXf_;     ///< del mundo a la imagen en caché (píxeles lógicos)
    QRectF stdCacheValid_;      ///< parte de la imagen ya dibujada (píxeles lógicos de la imagen)
    bool stdCacheDirty_ = true;
    // Al arrastrar o hacer zoom se dibuja la imagen anterior movida y escalada (no cuesta nada)
    // mientras otro hilo dibuja la nueva: la interfaz nunca espera a las trayectorias. Un dibujo
    // que ya no sirve (la vista se fue de su zona o cambió la escala) se cancela.
    QFutureWatcher<QImage> stdRender_;
    QTransform stdRenderXf_;    ///< del mundo a la imagen que se está dibujando
    quint64 stdRenderSerial_ = 0;
    std::shared_ptr<std::atomic<quint64>> stdCancel_ = std::make_shared<std::atomic<quint64>>(0);
    quint64 stdRequest_ = 0;    ///< número del último dibujo pedido (los anteriores se cancelan)
    QElapsedTimer lastInteraction_;
    int stdSyncRenders_ = 0, stdAsyncRenders_ = 0;
    StandardDragStats stdStats_;
    bool showGrid_ = true;
    bool showMachineArea_ = true;
    Tool tool_ = Tool::Pan;
    ViewSide side_ = ViewSide::Top;
    bool showOps_ = true;
    int selectedOp_ = -1;
    QList<QRectF> highlight_;
    int highlightLayer_ = -1;
    void drawHighlight(QPainter &p);
    bool onlySelected_ = false;
    bool showToolWidth_ = false;
    double layerDim_ = 1.0;

    double scale_ = 3.0;          // px/mm
    QPointF origin_{60, 400};     // posición en pantalla del origen (0,0) del mundo
    bool fittedOnce_ = false;
    bool userView_ = false;   // el usuario movió o acercó la vista

    bool panning_ = false;
    QPoint lastMouse_;

    std::shared_ptr<const tiles::Scene> scene_;
    quint64 sceneGen_ = 0;
    bool sceneDirty_ = true;
    std::vector<LayerCache> layerCache_;
    std::vector<OpCache> opCache_;
    QFutureWatcher<GeomBuild> geomBuild_;
    QHash<TileKey, Tile> tiles_;
    QSet<TileKey> inFlight_;
    QThreadPool pool_;
    std::shared_ptr<std::atomic<quint64>> levelSerial_;   ///< sube al cambiar de escala: lo pendiente de otra se omite
    double lastLevel_ = 0;
    int lastMirror_ = 1;
    quint64 useStamp_ = 0;
    // Vista general (toda la escena a baja resolución): lo que se ve mientras llegan los mosaicos
    QImage overview_;
    double overviewScale_ = 0;
    int overviewMirror_ = 1;
    QRect overviewDev_;
    quint64 overviewGen_ = 0;
    bool overviewBusy_ = false;
    bool everPainted_ = false;
    QMargins fitInsets_;
    double gridStep_ = 1;
    // Transición superior ↔ inferior: imagen antes / después y avance (−1 = sin transición)
    QPixmap flipFrom_, flipTo_;
    double flipT_ = -1;
    ::QVariantAnimation *flipAnim_ = nullptr;
    // Viñeta y luz cenital del fondo (caché por tamaño y color)
    QImage vignette_;
    QRgb vignetteKey_ = 0;
    void drawVignette(QPainter &p, const QColor &bg);

    enum class MeasureState { Idle, Dragging, Fixed } measure_ = MeasureState::Idle;
    QPointF m0_, m1_;             // mm
};

} // namespace adza::app
