// SPDX-License-Identifier: MIT
// Pestaña Control CNC. La conexión con GRBL llega en la Etapa G; desde la
// Etapa F aquí se ACTIVAN las correcciones de calibración que se aplican al
// G-code final (mapa de alturas y alineación por fiduciales o por bordes),
// con sus advertencias.
#pragma once

#include "calib/Calibration.h"

#include <QWidget>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QListWidget;
class QRadioButton;

namespace adza::app {

class ProjectModel;

class CncPage : public QWidget {
    Q_OBJECT
public:
    explicit CncPage(ProjectModel *model, QWidget *parent = nullptr);

    void setHeightMapEnabled(bool on);
    void setAlignMethod(calib::AlignMethod m);
    /// Avisos con la configuración actual (sin conocer aún la zona de corte).
    std::vector<calib::Notice> currentNotices() const;

signals:
    /// «Exportar G-code con correcciones…»
    void exportRequested();

private:
    void refresh();
    void store();

    ProjectModel *model_;
    bool updating_ = false;
    QCheckBox *heightMap_;
    QRadioButton *none_, *fid_, *edges_;
    QDoubleSpinBox *segment_;
    QLabel *hmState_, *alignState_;
    QListWidget *notices_;
};

} // namespace adza::app
