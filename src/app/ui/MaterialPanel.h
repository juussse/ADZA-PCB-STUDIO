// SPDX-License-Identifier: MIT
// Panel del material base (modo Sender estándar): tipo, tamaño y altura.
#pragma once

#include "machine/MachineProfile.h"

#include <QGroupBox>

class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace adza::app {

class ProjectModel;

class MaterialPanel : public QGroupBox {
    Q_OBJECT
public:
    explicit MaterialPanel(ProjectModel *model, QWidget *parent = nullptr);
    void setMachine(const machine::MachineProfile &m);

private:
    void populate();
    void apply();
    void validateNow();

    ProjectModel *model_;
    machine::MachineProfile machine_;
    bool hasMachine_ = false;
    bool loading_ = false;

    QComboBox *type_;
    QDoubleSpinBox *width_, *height_, *thickness_;
    QLabel *probes_, *validation_;
};

} // namespace adza::app
