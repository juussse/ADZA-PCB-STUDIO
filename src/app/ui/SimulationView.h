// SPDX-License-Identifier: MIT
// Vista de la simulación del G-code: planta (2D) o 3D en perspectiva.
//
// * La placa se dibuja como la real: núcleo de FR-4 claro y cobre en una o
//   en las dos caras (o la capa protectora si el trabajo usa el láser).
// * Arranque de material: un mapa de alturas por cara (sim::HeightMap) se
//   rebaja con la forma real de cada herramienta a medida que avanza la
//   reproducción; los archivos anteriores del trabajo ya aparecen mecanizados.
// * En 3D todo es geometría de verdad (Render3D, con búfer de profundidad): la
//   placa con sus ranuras, taladros y paredes, y la herramienta como sólido
//   minimalista translúcido (solo su forma) que la placa tapa píxel a píxel.
// * Cámara estándar o siguiendo la herramienta (giros y desplazamientos
//   relativos a ella) y cubo de orientación para elegir la vista.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera
#include "Render3D.h"
#include "board/BoardSetup.h"
#include "board/Placement.h"
#include "gcode/GcodeProgram.h"
#include "sim/MaterialSim.h"
#include "tools/Tool.h"

#include <QImage>
#include <QWidget>

#include <array>
#include <memory>
#include <vector>

namespace adza::app {

/// Un archivo del trabajo para la simulación.
struct SimFile {
    std::shared_ptr<const gcode::Program> prog;
    tools::Tool tool;
    bool hasTool = false;
    board::MachiningSide side = board::MachiningSide::Top;
};

/// Placa para el dibujo: material en coordenadas de trabajo (0..ancho × 0..alto).
struct SimBoard {
    double width = 100, height = 70, thickness = 1.6, copper = 0.035;
    bool copperOnTop = true;      ///< hay cobre en la cara que se mecaniza como «superior»
    bool copperOnBottom = true;   ///< hay cobre en la cara «inferior»
    board::FlipAxis flip = board::FlipAxis::AroundY;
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
    /// Durante la reproducción se dibuja a menor resolución para ir más fluido.
    void setInteractive(bool on)
    {
        interactive_ = on;
        update();
    }
    bool materialRemoval() const { return removal_; }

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
    }

public slots:
    void fit();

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
    QColor lineColor(const gcode::Move &m, bool done) const;
    void invalidateLines();

    // Material
    void rebuildBase();
    void advanceMaterial();
    void updateTexture(int side);
    QRgb cellColor(int side, int i, int j) const;

    // Dibujo
    void drawBoard(QPainter &p);
    void drawLines(QPainter &p, size_t from, size_t to, bool done) const;
    void drawToolPlan(QPainter &p, const cam::Point3 &pos, bool on);
    void updateFollow(const cam::Point3 &pos);
    void render3D(QPainter &p, const cam::Point3 &pos, size_t completed, bool toolOn);

    std::vector<SimFile> files_;
    int current_ = -1;
    SimBoard board_;
    bool jobUsesLaser_ = false;
    tools::Tool generic_;

    Mode mode_ = Mode::Plan;
    CameraMode camMode_ = CameraMode::Standard;
    double zScale_ = 10.0;
    bool showRapids_ = true, showPaths_ = true, removal_ = true;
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
    std::array<QImage, 2> tex_;
    std::array<std::vector<std::vector<float>>, 2> mips_;   ///< mínimos por niveles (malla 3D)
    Render3D r3d_;

    // Trayectorias en caché (cámara fija)
    QImage lines_, done_;
    size_t doneCount_ = 0;
    bool linesDirty_ = true;

    enum class Drag { None, Pan, Orbit } drag_ = Drag::None;
    QPoint last_;
};

} // namespace adza::app
