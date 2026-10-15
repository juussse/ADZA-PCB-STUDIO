// SPDX-License-Identifier: MIT
// Ajustes de GRBL ($$): lectura, edición con confirmación y comparación con
// el perfil de máquina (velocidades, aceleraciones, recorridos, husillo).
#pragma once

#include "machine/MachineProfile.h"

#include <QDialog>

class QLabel;
class QTableWidget;

namespace adza::app {

class GrblMachineLink;

class GrblSettingsDialog : public QDialog {
    Q_OBJECT
public:
    GrblSettingsDialog(GrblMachineLink *link, const machine::MachineProfile &profile, QWidget *parent = nullptr);

    /// Relee $$ de la máquina.
    bool reload();
    /// Cambia el valor mostrado de un ajuste (como si lo editara el usuario).
    void setPendingValue(int id, double value);
    /// Ajustes editados y aún no escritos.
    QList<int> pendingChanges() const;
    /// Escribe los cambios (pide confirmación). Devuelve cuántos se escribieron.
    int writeChanges();
    /// Perfil con las velocidades, aceleraciones y recorridos de la máquina.
    machine::MachineProfile profileFromMachine() const;

signals:
    void profileUpdateRequested(const machine::MachineProfile &profile);

private:
    void fill();
    int rowOf(int id) const;
    GrblMachineLink *link_;
    machine::MachineProfile profile_;
    QTableWidget *table_;
    QLabel *info_;
    bool filling_ = false;
};

} // namespace adza::app
