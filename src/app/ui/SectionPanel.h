// SPDX-License-Identifier: MIT
// Panel «Placa por secciones» de Preparar (modo Sender estándar): una placa más grande que el
// recorrido de la máquina se corta por partes. Aquí se configura el tamaño de las secciones,
// sus rectángulos (también se mueven arrastrándolos en el visor) y los tres fiduciales
// (colocados con el cursor y arrastrables), y se ve qué corta cada sección.
#pragma once

#include "calib/Sections.h"
#include "machine/MachineProfile.h"

#include <QGroupBox>

#include <functional>
#include <memory>

class QCheckBox;
class QDoubleSpinBox;
class QLabel;
class QComboBox;
class QListWidget;
class QTreeWidget;
class QPushButton;
class QTableWidget;

namespace adza::app {

class ProjectModel;
struct SectionsView;

class SectionPanel : public QGroupBox {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    SectionPanel(ProjectModel *model, MachineFn machine, QWidget *parent = nullptr);
    /// Reparto actual (lo calcula la ventana principal con el trabajo ya colocado).
    void setView(std::shared_ptr<const SectionsView> v);
    int selectedSection() const { return selected_; }
    void setSelectedSection(int index);

    // Acciones (también las usan las pruebas)
    void setEnabledPlan(bool on);
    /// Una sección más, en la primera posición de la rejilla de la placa que no está ocupada.
    void addSection();
    void removeSection();
    /// Cubre la placa con secciones del tamaño indicado, solapadas lo justo y en filas.
    void tileSections();
    /// Tres fiduciales cerca del centro de la placa (al alcance desde todas las secciones si se puede).
    void suggestFiducials();
    /// Olvida qué trayectorias están hechas y qué secciones se cortaron.
    void resetDone();

signals:
    void selectedSectionChanged(int index);
    void placeFiducialsRequested(bool on);

public slots:
    void placingFinished();

private:
    void refresh();
    void applyFields();
    void applyFiducialTable();
    void applySectionPosition();

    ProjectModel *model_;
    MachineFn machine_;
    std::shared_ptr<const SectionsView> view_;
    int selected_ = -1;
    bool loading_ = false;
    QCheckBox *enabled_;
    QDoubleSpinBox *secW_, *secH_, *fidD_, *secX_, *secY_, *overlap_;
    QTableWidget *fiducials_;
    QPushButton *place_, *suggest_, *add_, *remove_, *tile_, *reset_;
    QListWidget *list_;
    QComboBox *order_ = nullptr;
    QComboBox *fidKind_ = nullptr;   ///< sonda 3D / taladros finos marcados con el láser
    QListWidget *noMix_ = nullptr;
    QLabel *cutOrder_ = nullptr;
    QComboBox *strategy_ = nullptr;
    QTreeWidget *planTree_ = nullptr;
    QPushButton *stepUp_ = nullptr, *stepDown_ = nullptr, *autoPlan_ = nullptr;
    /// Los pasos del plan de corte de lo que falta (con el orden a mano).
    std::vector<calib::PlanStep> planSteps() const;
    void setManualOrder(const std::vector<std::string> &keys);
    void moveStep(int row, int delta);
    QLabel *precision_ = nullptr;   ///< separación de los fiduciales y error estimado en el extremo
    /// Orden previsto de lo que falta (sección · programa · herramienta).
    QString cutOrderText() const;
    QLabel *travel_, *summary_, *notes_;
    QWidget *body_;
};

} // namespace adza::app
