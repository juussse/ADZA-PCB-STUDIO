// SPDX-License-Identifier: MIT
// Pestaña Calibración (Etapa F): mapa de alturas, agujeros fiduciales y
// bordes de la placa, medidos con las sondas sobre la placa real.
//
// Hasta la Etapa G la máquina es SIMULADA: una placa «real» desplazada,
// girada, inclinada y ondulada, con los fiduciales taladrados. Sirve para
// ensayar todo el flujo; las mismas rutinas hablarán con GRBL en la Etapa G.
// Las correcciones medidas se activan en la pestaña CNC.
#pragma once

#include "calib/Calibration.h"
#include "calib/ProbeRoutines.h"
#include "machine/MachineProfile.h"

#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

namespace adza::app {

class ProjectModel;
class SimulatedMachineLink;
class MachineLink;

/// Vista en planta de la máquina (coordenadas de trabajo): placa nominal,
/// placa real (en la simulación), herramienta, mapa de alturas, fiduciales y bordes.
class MachineView : public QWidget {
    Q_OBJECT
public:
    explicit MachineView(QWidget *parent = nullptr);

    MachineLink *link = nullptr;
    double nominalW = 100, nominalH = 70;
    const calib::HeightGrid *heightMap = nullptr;
    std::vector<geo::Point> fiducialNominal;
    std::vector<calib::FiducialMeasurement> fiducialMeasured;
    double fiducialDiameter = 3;
    int selectedFiducial = -1;
    geo::Point prediction;
    bool hasPrediction = false;
    const calib::EdgeResult *edges = nullptr;
    const calib::Rigid2D *fit = nullptr;          ///< placa estimada (ajuste vigente)
    double toolRadius = 0.5;

    /// Acerca la vista a la herramienta (para alinear a ojo).
    void setZoomToTool(bool on);
    bool zoomToTool() const { return zoomTool_; }

protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

private:
    QPointF map(double x, double y) const;
    double scale() const;
    bool zoomTool_ = false;
    double zoom_ = 1.0;
    QPointF pan_;
    QPoint last_;
};

class CalibrationPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    CalibrationPage(ProjectModel *model, MachineFn machine, QWidget *parent = nullptr);

    SimulatedMachineLink *simulatedMachine() const { return sim_; }
    MachineView *view() const { return view_; }
    board::MachiningSide side() const;
    void setSide(board::MachiningSide s);
    /// Índice de la sonda del perfil que se usa (-1 = ninguna).
    void selectProbe(int index);

    // Acciones (también las usan las pruebas)
    void jog(double dx, double dy, double dz);
    void goTo(double x, double y);
    void setXYZeroHere();
    /// Cero Z con la sonda de continuidad en la posición actual.
    bool zeroZWithContinuity();
    void mountSelectedProbe();
    void mountTool();
    bool measureHeightMap();
    void clearHeightMap();
    void goToReference();
    void suggestFiducials();
    void setFiducialKind(board::FiducialKind k);
    void addFiducialOperation();
    void goToFiducial(int index);
    /// Fiducial fino (o cualquiera): la posición actual de la herramienta es su centro.
    bool assignFiducial(int index);
    /// Fiducial ancho: la sonda 3D mide el centro (busca el agujero si hace falta).
    bool probeFiducial(int index);
    void clearFiducial(int index);
    bool measureEdges();
    /// Placa simulada a partir del proyecto (desplazada, girada, inclinada, con fiduciales).
    void resetSimulatedBoard();

    QString lastLog() const;
    QString lastResult() const;

private:
    void refresh();
    void refreshFiducialTables();
    void storeFiducialDefinition();
    void updateFit(calib::SideCalibration &sc);
    calib::SideCalibration sideData() const;
    void commit(const calib::SideCalibration &sc);
    std::vector<geo::Point> nominalFiducials() const;
    const machine::ProbeConfig *probe() const;
    bool confirmStart(const QString &what, bool needs3D);
    void report(const calib::RoutineResult &r, const QString &title, bool popupOnSuccess = true);
    calib::RoutineContext context();
    bool send(const std::string &line);

    ProjectModel *model_;
    MachineFn machineFn_;
    machine::MachineProfile machine_;
    SimulatedMachineLink *sim_;
    MachineView *view_;
    bool updating_ = false;
    calib::SideCalibration cache_;   ///< copia para la vista

    QComboBox *side_, *probe_;
    QLabel *pos_, *machineInfo_, *result_;
    QDoubleSpinBox *step_, *gotoX_, *gotoY_;
    QPlainTextEdit *log_;
    // Mapa de alturas
    QDoubleSpinBox *hx0_, *hy0_, *hx1_, *hy1_, *hClear_, *hBelow_;
    QSpinBox *hnx_, *hny_;
    QLabel *hInfo_;
    // Fiduciales
    QComboBox *fKind_;
    QDoubleSpinBox *fDia_;
    QSpinBox *fCount_;
    QTableWidget *fDef_, *fMeas_;
    QLabel *fInfo_;
    // Bordes
    QDoubleSpinBox *eX_, *eY_, *eW_, *eH_, *eStep_;
    QSpinBox *ePts_;
    QLabel *eInfo_;
    QCheckBox *zoomTool_;
};

} // namespace adza::app
