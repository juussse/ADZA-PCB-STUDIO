// SPDX-License-Identifier: MIT
// Vista de la simulación del G-code: planta (2D) o 3D en perspectiva, con lo
// ya recorrido resaltado, la herramienta en su posición y las pausas marcadas.
//
// Para que la reproducción sea fluida con programas grandes, el recorrido
// completo (atenuado) y lo ya ejecutado se pintan en dos imágenes en caché; en
// cada fotograma solo se añaden los movimientos nuevos.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera
#include "gcode/GcodeProgram.h"

#include <QImage>
#include <QWidget>

#include <memory>

namespace adza::app {

class SimulationView : public QWidget {
    Q_OBJECT
public:
    enum class Mode { Plan, ThreeD };

    explicit SimulationView(QWidget *parent = nullptr);

    /// Programa a mostrar y material (0..w × 0..h, espesor) en coordenadas de trabajo.
    void setProgram(std::shared_ptr<const gcode::Program> p, double stockW, double stockH, double thickness);
    void setTime(double seconds);
    void setMode(Mode m);
    Mode mode() const { return mode_; }
    void setZScale(double s);
    void setShowRapids(bool on);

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
    bool map(const cam::Point3 &p, QPointF &out) const;
    QColor colorOf(const gcode::Move &m, bool done) const;
    void invalidate();
    void rebuildBase();
    void drawMoves(QPainter &p, size_t from, size_t to, bool done) const;
    void drawStock(QPainter &p) const;

    std::shared_ptr<const gcode::Program> prog_;
    double stockW_ = 100, stockH_ = 70, thickness_ = 1.6;
    double maxDepth_ = 0.1;
    Mode mode_ = Mode::Plan;
    double zScale_ = 1.0;
    bool showRapids_ = true;
    double t_ = 0;

    // Planta
    double scale_ = 4.0;
    QPointF origin_{60, 400};
    // 3D
    OrbitCamera cam_;

    bool userMoved_ = false;   ///< el usuario movió la vista: no reajustar al redimensionar
    QImage base_, done_;
    size_t doneCount_ = 0;
    bool dirty_ = true;

    enum class Drag { None, Pan, Orbit } drag_ = Drag::None;
    QPoint last_;
};

} // namespace adza::app
