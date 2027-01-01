// SPDX-License-Identifier: MIT
// Gestión de perfiles de máquina (crear, editar, duplicar, borrar, activar).
#pragma once

#include "machine/MachineProfile.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace adza::app {

class MachineProfileStore;

class MachineProfileDialog : public QDialog {
    Q_OBJECT
public:
    explicit MachineProfileDialog(MachineProfileStore *store, QWidget *parent = nullptr);

signals:
    /// Se guardó, borró o activó algún perfil.
    void profilesChanged();

protected:
    void reject() override;

private:
    void reloadList(const QString &select = {});
    void loadProfile(const QString &name);
    void populate();
    void collect();
    void populateProbe();
    void collectProbe();
    void refreshProbeList();
    void validateNow();
    void setDirty(bool d = true);
    bool confirmDiscard();
    bool save();
    QString uniqueName(const QString &base) const;

    MachineProfileStore *store_;
    machine::MachineProfile current_;
    QString originalName_;   // nombre con el que está guardado (vacío si es nuevo)
    bool dirty_ = false;
    bool loading_ = false;
    int probeIndex_ = -1;

    QListWidget *list_;
    QPushButton *btnNew_, *btnDuplicate_, *btnDelete_;
    QWidget *editor_;

    QLineEdit *name_, *model_, *firmware_;
    QComboBox *controller_, *baud_;
    QDoubleSpinBox *travelX_, *travelY_, *travelZ_;
    QCheckBox *homing_;
    QDoubleSpinBox *feedXY_, *feedZ_, *rpmMin_, *rpmMax_, *safeZ_;
    QDoubleSpinBox *accelXY_, *accelZ_, *junction_, *toolChangeZ_, *spinup_, *laserMaxS_, *laserPointerS_;
    QDoubleSpinBox *laserOffX_ = nullptr, *laserOffY_ = nullptr;
    QLabel *laserOffInfo_ = nullptr;
    QCheckBox *laserShares_ = nullptr, *autoLaser_ = nullptr;

    QListWidget *probes_;
    QComboBox *activeProbe_;
    QPushButton *btnAddCont_, *btnAdd3D_, *btnRemoveProbe_;
    QWidget *probeForm_;
    QLineEdit *probeName_;
    QComboBox *probeType_;
    QCheckBox *probeEnabled_;
    QDoubleSpinBox *tipDia_, *plate_, *zOffset_, *seek_, *latch_, *maxTravel_, *retract_, *repeat_;
    QLabel *probeCaps_;

    QLabel *validation_;
    QPushButton *btnSave_, *btnActivate_;
    QLabel *activeLabel_;
};

} // namespace adza::app
