// SPDX-License-Identifier: MIT
// Visor 2D de capas. El modelo está en mm con Y hacia arriba; la inversión
// de Y se hace aquí, en la transformación de pantalla.
#pragma once

#include "ViewerTiles.h"
#include "gcode/GcodeProgram.h"
#include "machine/MachineProfile.h"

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

#include <atomic>
#include <memory>
#include <vector>

namespace adza::app {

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
    /// Veces que se dibujaron las trayectorias del modo estándar en el hilo de la interfaz y en
    /// otro hilo (pruebas: al arrastrar o hacer zoom no se dibujan en el de la interfaz).
    int standardRenders(bool background) const { return background ? stdAsyncRenders_ : stdSyncRenders_; }
    bool standardRenderRunning() const { return stdRender_.isRunning(); }
    void setShowGrid(bool on);
    void setShowMachineArea(bool on);
    void setTool(Tool t);
    void setViewSide(ViewSide s);
    /// Trayectorias de las operaciones
    void setShowOperations(bool on);
    void setSelectedOperation(int index);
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
    /// Dibuja las trayectorias del programa (con el nivel de detalle del zoom) en `stdCache_`.
    void renderStandardCache();
    /// Pide en otro hilo la imagen de las trayectorias para la vista actual (al mover o hacer zoom).
    void requestStandardRender();
    void standardRenderFinished();
    std::vector<std::shared_ptr<const gcode::Program>> stdPrograms_;
    /// Trayectorias como polilíneas, por tipo (rápido, avance, fuera del material) y nivel de
    /// detalle: el nivel k quita los puntos a menos de kStdLodTol[k] mm del anterior. Un programa
    /// de arcos pequeños tiene cientos de miles de tramos de 0,1 mm; a 4 px/mm basta una fracción.
    /// Inmutables una vez hechas: el hilo que dibuja guarda su propia referencia.
    static constexpr int kStdLods = 5;
    struct StdPaths {
        std::vector<QPolygonF> lines[3][kStdLods];
        size_t points[kStdLods] = {};
    };
    static QImage renderStandardImage(const StdPaths &paths, const QTransform &xf, QSize size, qreal dpr, double scale);
    std::shared_ptr<const StdPaths> stdPaths_;
    quint64 stdSerial_ = 0;     ///< cambia con cada versión de las trayectorias
    QRectF stdBounds_;
    QImage stdCache_;           ///< trayectorias ya dibujadas para la vista `stdCacheXf_`
    QTransform stdCacheXf_;
    bool stdCacheDirty_ = true;
    // Al arrastrar o hacer zoom se dibuja la imagen anterior movida y escalada (no cuesta nada)
    // mientras otro hilo dibuja la nueva: la interfaz nunca espera a las trayectorias
    QFutureWatcher<QImage> stdRender_;
    QTransform stdRenderXf_;
    quint64 stdRenderSerial_ = 0;
    bool stdRenderPending_ = false;
    QElapsedTimer lastInteraction_;
    int stdSyncRenders_ = 0, stdAsyncRenders_ = 0;
    bool showGrid_ = true;
    bool showMachineArea_ = true;
    Tool tool_ = Tool::Pan;
    ViewSide side_ = ViewSide::Top;
    bool showOps_ = true;
    int selectedOp_ = -1;
    bool onlySelected_ = false;
    bool showToolWidth_ = false;
    double layerDim_ = 1.0;

    double scale_ = 3.0;          // px/mm
    QPointF origin_{60, 400};     // posición en pantalla del origen (0,0) del mundo
    bool fittedOnce_ = false;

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

    enum class MeasureState { Idle, Dragging, Fixed } measure_ = MeasureState::Idle;
    QPointF m0_, m1_;             // mm
};

} // namespace adza::app
