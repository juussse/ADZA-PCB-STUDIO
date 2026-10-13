// SPDX-License-Identifier: MIT
// Visor 2D de capas. El modelo está en mm con Y hacia arriba; la inversión
// de Y se hace aquí, en la transformación de pantalla.
#pragma once

#include "machine/MachineProfile.h"

#include <QPointF>
#include <QRectF>
#include <QTransform>
#include <QWidget>

namespace adza::app {

class ProjectModel;

class PcbViewer : public QWidget {
    Q_OBJECT
public:
    enum class Tool { Pan, Measure };
    /// Cara desde la que se mira. La vista inferior es un espejo horizontal
    /// de pantalla (la placa vista desde abajo); no altera el modelo ni define
    /// el eje físico de volteo, que se configura en la placa.
    enum class ViewSide { Top, Bottom };

    explicit PcbViewer(ProjectModel *model, QWidget *parent = nullptr);

    void setMachine(const machine::MachineProfile &m);
    void setShowGrid(bool on);
    void setShowMachineArea(bool on);
    void setTool(Tool t);
    void setViewSide(ViewSide s);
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
    double mirror() const { return side_ == ViewSide::Bottom ? -1.0 : 1.0; }
    void drawLayers(QPainter &p);
    void drawMeasurement(QPainter &p);
    void drawOverlay(QPainter &p);
    void zoomAt(const QPointF &screen, double factor);
    QString measurementText() const;

    ProjectModel *model_;
    machine::MachineProfile machine_;
    bool hasMachine_ = false;
    bool showGrid_ = true;
    bool showMachineArea_ = true;
    Tool tool_ = Tool::Pan;
    ViewSide side_ = ViewSide::Top;

    double scale_ = 3.0;          // px/mm
    QPointF origin_{60, 400};     // posición en pantalla del origen (0,0) del mundo
    bool fittedOnce_ = false;

    bool panning_ = false;
    QPoint lastMouse_;

    enum class MeasureState { Idle, Dragging, Fixed } measure_ = MeasureState::Idle;
    QPointF m0_, m1_;             // mm
};

} // namespace adza::app
