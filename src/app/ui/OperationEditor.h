// SPDX-License-Identifier: MIT
// Editor de los parámetros de una operación de manufactura.
#pragma once

#include "tools/Tool.h"

#include <QWidget>

#include <functional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QSpinBox;

namespace adza::app {

class ProjectModel;

class OperationEditor : public QWidget {
    Q_OBJECT
public:
    using LibraryFn = std::function<std::vector<tools::Tool>()>;
    OperationEditor(ProjectModel *model, LibraryFn library, QWidget *parent = nullptr);

    void setOperation(int index);
    int operation() const;
    /// Vuelve a cargar la lista de herramientas (tras editar la biblioteca).
    void refreshTools();

private:
    void populate();
    void collect();
    void updateRows();
    void updateWidthInfo();

    ProjectModel *model_;
    LibraryFn library_;
    std::string id_;            ///< operación editada (por identificador: los índices cambian)
    int index_ = -1;            ///< índice actual de id_ (se recalcula)
    bool loading_ = false;

    QFormLayout *form_;
    QLabel *type_;
    QLineEdit *name_;
    QComboBox *side_, *tool_, *boundary_, *contourSide_, *laserMode_;
    QDoubleSpinBox *depth_, *overlap_, *clearance_, *drillTol_, *breakthrough_, *tabWidth_, *tabHeight_, *hatch_;
    QSpinBox *passes_, *tabCount_, *rings_;
    QCheckBox *plated_, *nonPlated_, *invert_;
    QLabel *widthInfo_;
    // Pausa
    QLineEdit *pauseMsg_;
    QLabel *pauseInfo_;
    QCheckBox *automatic_, *recal_;
};

} // namespace adza::app
