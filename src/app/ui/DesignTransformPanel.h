// SPDX-License-Identifier: MIT
// Transformaciones del DISEÑO (rotar / desplazar el Gerber completo).
// No son operaciones de manufactura: solo cambian dónde queda el diseño
// sobre el material antes de empezar la placa.
#pragma once

#include <QGroupBox>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;

namespace adza::app {

class ProjectModel;

class DesignTransformPanel : public QGroupBox {
    Q_OBJECT
public:
    explicit DesignTransformPanel(ProjectModel *model, QWidget *parent = nullptr);

    void rotateBy(double deg);
    void centerOnStock();
    void resetPlacement();
    /// Desplaza el diseño (dx, dy) mm.
    void nudge(double dx, double dy);

private:
    void populate();
    void applyFields();

    ProjectModel *model_;
    bool loading_ = false;
    QDoubleSpinBox *angle_, *dx_, *dy_, *step_;
    QPushButton *rotL_, *rotR_, *rot180_, *center_, *reset_;
    QList<QPushButton *> nudges_;
    QCheckBox *lock_;
    QLabel *state_;
};

} // namespace adza::app
