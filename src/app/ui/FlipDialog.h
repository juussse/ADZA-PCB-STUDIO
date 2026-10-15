// SPDX-License-Identifier: MIT
// Etapa H: volteo guiado de la placa (doble cara).
//
// Se abre al terminar la cara superior, antes del primer archivo de la
// inferior: explica cómo voltear (con un dibujo del antes y el después), borra
// las medidas viejas de la cara inferior, guía la medición de los fiduciales
// desde esa cara (a ojo o con la sonda 3D) y comprueba el ajuste (volteo sobre
// el eje equivocado, fiduciales que no casan, desplazamientos grandes). Al
// continuar, la pestaña Dispositivo vuelve a generar la cara inferior con esa
// alineación.
#pragma once

#include "calib/DoubleSide.h"
#include "machine/MachineProfile.h"

#include <QDialog>
#include <QWidget>

class QComboBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace adza::app {

class CalibrationPage;
class MachineLink;
class ProjectModel;

/// Dibujo del volteo: la placa antes y después, con los fiduciales, una
/// esquina marcada para ver hacia dónde va y el origen X0 Y0.
class FlipDiagram : public QWidget {
    Q_OBJECT
public:
    explicit FlipDiagram(ProjectModel *model, QWidget *parent = nullptr);
    QSize sizeHint() const override { return {360, 190}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    ProjectModel *model_;
};

class FlipDialog : public QDialog {
    Q_OBJECT
public:
    FlipDialog(ProjectModel *model, CalibrationPage *calib, MachineLink *link, const machine::MachineProfile &machine,
               QWidget *parent = nullptr);

    // Acciones (también las usan las pruebas)
    void raiseToChangeHeight();
    void selectFiducial(int index);
    void goToSelected();
    bool assignSelected();     ///< a ojo: la posición actual es el centro
    bool probeSelected();      ///< sonda 3D
    void clearSelected();
    bool measureHeightMap();
    calib::FlipCheck check() const;
    /// Continuar con la cara inferior: exige un ajuste válido (o confirmar que se sigue sin alinear).
    bool tryContinue();

private:
    void refresh();
    ProjectModel *model_;
    CalibrationPage *calib_;
    MachineLink *link_;
    machine::MachineProfile machine_;
    QTableWidget *table_;
    QLabel *result_, *hmInfo_, *pos_;
    QPushButton *continue_, *probeBtn_, *hmBtn_;
    QComboBox *step_;
    int selected_ = 0;
};

} // namespace adza::app
