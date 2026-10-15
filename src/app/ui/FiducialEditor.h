// SPDX-License-Identifier: MIT
// Definición de los agujeros fiduciales (tipo, diámetro, cantidad y posiciones), en el
// panel de la operación «Agujeros fiduciales». Lee y escribe el proyecto: Dispositivo →
// Calibración usa estas posiciones para medir, sin tener que definirlas allí.
#pragma once

#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QSpinBox;
class QTableWidget;

namespace adza::app {

class ProjectModel;

class FiducialEditor : public QWidget {
    Q_OBJECT
public:
    explicit FiducialEditor(ProjectModel *model, QWidget *parent = nullptr);
    /// Vuelve a leer el proyecto.
    void refresh();
    /// Posiciones sugeridas en las esquinas del material (asimétricas).
    void suggest();

private:
    void store();
    void setKind(int index);

    ProjectModel *model_;
    QComboBox *kind_;
    QDoubleSpinBox *diameter_;
    QSpinBox *count_;
    QTableWidget *table_;
    QLabel *info_;
    bool updating_ = false;
};

} // namespace adza::app
