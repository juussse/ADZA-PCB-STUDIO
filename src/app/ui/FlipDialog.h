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

class QCheckBox;
class QComboBox;
class QGroupBox;
class QRadioButton;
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
    /// `fresh` = primera vez que se abre en este volteo: se olvidan las medidas viejas
    /// de la cara inferior. Al volver a abrirla (tras cerrarla con Esc) se conservan.
    FlipDialog(ProjectModel *model, CalibrationPage *calib, MachineLink *link, const machine::MachineProfile &machine,
               QWidget *parent = nullptr, bool fresh = true);

    /// Cómo se recupera la posición tras voltear.
    enum class Mode {
        FixedSupports,  ///< agujeros de sujeción simétricos en soportes fijos: misma posición, alineación de la cara superior
        Remeasure,      ///< medir de nuevo desde abajo (fiduciales, o bordes si es el método elegido)
    };
    void setMode(Mode m);
    Mode mode() const;
    /// El operador comprobó que la esquina marcada quedó donde indica el dibujo.
    void setOrientationConfirmed(bool on);
    /// Resumen para la consola.
    QString summary() const;

    // Acciones (también las usan las pruebas)
    void raiseToChangeHeight();
    void selectFiducial(int index);
    void goToSelected();
    bool assignSelected();     ///< a ojo: la posición actual es el centro
    bool probeSelected();      ///< sonda 3D
    void clearSelected();
    bool measureHeightMap();
    bool measureEdges();       ///< bordes de la cara inferior (sonda 3D)
    calib::FlipCheck check() const;
    /// Continuar con la cara inferior: exige un ajuste válido (o confirmar que se sigue sin alinear).
    bool tryContinue();
    /// Cambiar la zona y los puntos del mapa de alturas de esta cara.
    void editHeightMapArea();
    /// Casilla «Mover con el teclado» (la conecta la pestaña Dispositivo).
    QCheckBox *keyboardCheck() const { return keys_; }
    /// Cerrada sin continuar ni detener (Esc, «Cerrar y seguir después»): se vuelve sin perder lo hecho.
    bool postponed() const { return later_; }
    bool stopped() const { return stopped_; }
    void closeLater();
    void reject() override;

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
    QRadioButton *fixed_, *remeasure_;
    QCheckBox *orientation_;
    QGroupBox *gFid_;
    QPushButton *edgesBtn_;
    QLabel *modeInfo_;
    double verifyError_ = 0;
    QCheckBox *keys_ = nullptr;
    bool later_ = false, stopped_ = false;
};

} // namespace adza::app
