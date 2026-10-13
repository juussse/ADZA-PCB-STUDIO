// SPDX-License-Identifier: MIT
// Vista previa 3D de la placa: material con su espesor y las capas de cada
// cara sobre su superficie.
//
// Técnica: cada capa es plana (z constante) y la proyección en perspectiva de
// un plano es una homografía 2D, de modo que las rutas ya preparadas para el
// visor 2D se dibujan con QPainter y una QTransform proyectiva, sin OpenGL.
// Es suficiente para la vista previa; la simulación de arranque de material
// (Etapa E) necesitará un renderizado con profundidad (OpenGL/RHI).
#pragma once

#include <QPointF>
#include <QWidget>

#include <array>

namespace adza::app {

class ProjectModel;

struct Vec3 {
    double x = 0, y = 0, z = 0;
};

/// Cámara orbital con perspectiva (mm; Z hacia arriba, superficie superior
/// del cobre en z = 0).
class OrbitCamera {
public:
    double yawDeg = -30;      ///< giro alrededor de Z
    double pitchDeg = 35;     ///< elevación; negativa = vista desde abajo
    double distance = 250;    ///< mm
    Vec3 target;
    double fovDeg = 35;

    Vec3 position() const;
    /// Proyecta a píxeles; devuelve false si el punto queda detrás de la cámara.
    bool project(const Vec3 &p, double width, double height, QPointF &out) const;
};

class PcbViewer3D : public QWidget {
    Q_OBJECT
public:
    explicit PcbViewer3D(ProjectModel *model, QWidget *parent = nullptr);

    OrbitCamera &camera() { return cam_; }

public slots:
    void viewIsometric();
    void viewFromTop();
    void viewFromBottom();
    void fitToBoard();

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void wheelEvent(QWheelEvent *) override;

private:
    QRectF boardRect() const;
    bool planeTransform(double z, const QRectF &rect, QTransform &out) const;
    void drawFace(QPainter &p, const std::array<Vec3, 4> &quad, const QColor &c);

    ProjectModel *model_;
    OrbitCamera cam_;
    bool fitted_ = false;
    enum class Drag { None, Orbit, Pan } drag_ = Drag::None;
    QPoint last_;
};

} // namespace adza::app
