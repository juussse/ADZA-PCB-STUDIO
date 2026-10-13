// SPDX-License-Identifier: MIT
// Panel de configuración de la placa y del material bruto.
#pragma once

#include "machine/MachineProfile.h"

#include <QGroupBox>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPushButton;

namespace adza::app {

class ProjectModel;

class BoardSetupPanel : public QGroupBox {
    Q_OBJECT
public:
    explicit BoardSetupPanel(ProjectModel *model, QWidget *parent = nullptr);
    void setMachine(const machine::MachineProfile &m);

private:
    void populate();
    void apply();
    void validateNow();

    ProjectModel *model_;
    machine::MachineProfile machine_;
    bool hasMachine_ = false;
    bool loading_ = false;

    QComboBox *sides_, *copperSide_, *flipAxis_, *copper_;
    QDoubleSpinBox *thickness_, *width_, *height_, *posX_, *posY_, *margin_;
    QPushButton *fit_;
    QLabel *validation_;
};

} // namespace adza::app
