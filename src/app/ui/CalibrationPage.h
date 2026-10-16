// SPDX-License-Identifier: MIT
// Panel de calibración (Etapa F) dentro de la pestaña Control CNC: mapa de
// alturas, agujeros fiduciales y bordes de la placa, medidos con las sondas
// sobre la placa real. Usa el enlace con la máquina y el visualizador de la
// pestaña CNC; dibuja sus mediciones como una capa del visualizador.
//
// Hasta la Etapa G la máquina es SIMULADA: una placa «real» desplazada,
// girada, inclinada y ondulada, con los fiduciales taladrados. Sirve para
// ensayar todo el flujo; las mismas rutinas hablarán con GRBL en la Etapa G.
// Las correcciones medidas se activan en la pestaña CNC.
#pragma once

#include "calib/Calibration.h"
#include "calib/ProbeRoutines.h"
#include "machine/MachineProfile.h"

#include <algorithm>
#include <QPointF>
#include <QStringList>
#include <QWidget>

#include <functional>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPainter;
class QPushButton;
class QSpinBox;
class QTableWidget;
class QTabWidget;

namespace adza::app {

class ProjectModel;
class SimulatedMachineLink;
class MachineLink;
class StepIndicator;

class CalibrationPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    CalibrationPage(ProjectModel *model, MachineFn machine, MachineLink *link, QWidget *parent = nullptr);
    /// Cambia la máquina (simulada o GRBL real) con la que se mide.
    void setLink(MachineLink *link);
    MachineLink *link() const { return link_; }

    /// Máquina simulada activa (nula con GRBL real).
    SimulatedMachineLink *simulatedMachine() const { return sim_; }
    /// Dibuja las mediciones (placa real simulada, malla del mapa de alturas,
    /// fiduciales, bordes, placa estimada) sobre el visualizador.
    void paintOverlay(QPainter &p, const std::function<bool(double, double, double, QPointF &)> &map, double pxPerMm,
                      bool threeD) const;

    /// Cómo se dibuja el mapa de alturas: colores, relieve exagerado o solo los puntos.
    enum class HeightView { Colors, Relief, Points };
    void setHeightMapView(HeightView v);
    HeightView heightMapView() const;
    /// Exageración del relieve (0 = automática: el desnivel se ve de unos 3 mm).
    void setReliefExaggeration(double k);
    double reliefExaggeration() const;
    /// Ajusta la zona del mapa a la placa completa (su posición real si ya se
    /// alineó), 1 mm dentro del borde, con la misma separación entre puntos.
    void fitHeightMapToBoard();
    calib::GridSpec heightMapGrid() const;
    void setHeightMapGrid(const calib::GridSpec &g);
    /// Puntos de la rejilla que caen sobre un taladro o fiducial (índices j·nx + i).
    std::vector<int> heightMapHoleConflicts() const;
    board::MachiningSide side() const;
    void setSide(board::MachiningSide s);
    /// Índice de la sonda del perfil que se usa (-1 = ninguna).
    void selectProbe(int index);
    /// Avance de los movimientos manuales (botones de Mover), mm/min.
    /// Punto de referencia del mapa de alturas: posición de la herramienta / centro de la placa.
    void setReferenceHere();
    void setReferenceCenter();
    void setManualFeed(double f) { manualFeed_ = std::max(1.0, f); }
    double manualFeed() const { return manualFeed_; }

    /// Vuelve a leer el proyecto y el perfil de máquina (sondas incluidas).
    void refresh();
    /// Lista de sondas = las del perfil de máquina actual (cambia al editar el perfil).
    void syncProbes();

protected:
    void showEvent(QShowEvent *e) override;

public:

    // Acciones (también las usan las pruebas)
    void jog(double dx, double dy, double dz);
    void goTo(double x, double y);
    void setXYZeroHere();
    /// Cero de trabajo en los ejes elegidos, en la posición actual (Z: a ojo, sin sonda).
    bool setAxesZeroHere(bool x, bool y, bool z);
    /// Cero Z con la sonda de continuidad en la posición actual.
    bool zeroZWithContinuity();
    void mountSelectedProbe();
    void mountTool();
    bool measureHeightMap();
    void clearHeightMap();
    /// Olvida los bordes medidos en la cara actual.
    void clearEdges();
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

signals:
    /// Órdenes y respuestas de la última rutina (para la consola).
    void logText(const QString &text);
    /// Cambiaron las mediciones o la selección: hay que redibujar la capa.
    void overlayChanged();
    /// Alineación a ojo: ampliar la vista en la herramienta.
    void zoomToToolRequested(bool on);
    /// Último paso del asistente: revisar y activar las correcciones.
    void reviewRequested();
    /// «Definir posiciones en Operaciones»: abrir la operación «Agujeros fiduciales».
    void editFiducialsRequested();

private:

    void updateSteps();
    void refreshFiducialTables();
    void updateFit(calib::SideCalibration &sc);
    calib::SideCalibration sideData() const;
    void commit(const calib::SideCalibration &sc);
    std::vector<geo::Point> nominalFiducials() const;
    const machine::ProbeConfig *probe() const;
    bool confirmStart(const QString &what, bool needs3D);
    void report(const calib::RoutineResult &r, const QString &title, bool popupOnSuccess = true);
    calib::RoutineContext context();
    std::vector<calib::HoleMark> holesForSide() const;
    double probeClearance() const;
    const calib::Rigid2D *currentFit() const;
    /// Zona útil de la placa para el mapa (1 mm dentro del borde, en su posición real si se alineó).
    geo::BBox boardArea() const;
    void updatePlan();
    bool send(const std::string &line);

    ProjectModel *model_;
    MachineFn machineFn_;
    machine::MachineProfile machine_;
    SimulatedMachineLink *sim_ = nullptr;
    MachineLink *link_ = nullptr;
    /// Monta la sonda: en la simulada, al momento; con la máquina real, se pide al operador.
    bool mountProbe(const machine::ProbeConfig &probe);
    void refreshMachineInfo();
    bool updating_ = false;
    int selectedFiducial_ = -1;
    geo::Point prediction_{0.0, 0.0};
    bool hasPrediction_ = false;
    QStringList log_;
    calib::SideCalibration cache_;   ///< copia para la vista

    StepIndicator *steps_ = nullptr;
    QTabWidget *methods_ = nullptr;
    bool zZero_ = false;          ///< se fijó el cero Z con la sonda en esta sesión
    QComboBox *side_, *probe_;
    QLabel *machineInfo_, *result_;
    // Mapa de alturas
    QDoubleSpinBox *hx0_, *hy0_, *hx1_, *hy1_, *hClear_, *hBelow_, *hRetract_;
    QSpinBox *hnx_, *hny_;
    QComboBox *hView_;
    QDoubleSpinBox *hExag_;
    calib::GridSpec plan_;
    std::vector<int> planConflicts_;
    QLabel *hInfo_;
    // Fiduciales
    QLabel *fDefInfo_ = nullptr;     ///< resumen de los fiduciales definidos en Operaciones
    QString fiducialSig_;
    double manualFeed_ = 1000;
    QDoubleSpinBox *refX_ = nullptr, *refY_ = nullptr;   ///< punto de referencia del mapa de alturas
    bool refCentered_ = true, settingRef_ = false;            ///< posiciones y diámetro vistos la última vez
    QTableWidget *fMeas_;
    QLabel *fInfo_;
    // Bordes
    QDoubleSpinBox *eX_, *eY_, *eW_, *eH_, *eStep_, *eCorner_;
    QDoubleSpinBox *eInset_, *eSearch_, *eClear_, *eRetreat_, *eRetract_;
    QSpinBox *ePts_;
    QLabel *eInfo_;
};

} // namespace adza::app
