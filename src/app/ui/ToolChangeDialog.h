// SPDX-License-Identifier: MIT
// Ventana emergente entre dos archivos del trabajo: indica qué hacer (cambiar
// la herramienta, voltear la placa…), permite mover los ejes, volver a fijar
// el cero Z con la sonda de continuidad o con el método del papel, y pasar al
// archivo siguiente cuando el usuario lo decida.
#pragma once

#include "cam/GrblPost.h"
#include "machine/MachineProfile.h"

#include <QDialog>

class QButtonGroup;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;

namespace adza::app {

class MachineLink;

class ToolChangeDialog : public QDialog {
    Q_OBJECT
public:
    /// `link` puede ser nulo o estar desconectado: entonces el diálogo solo
    /// indica los pasos y el usuario los hace con su programa de envío.
    ToolChangeDialog(const cam::GcodeFile &next, const machine::MachineProfile &machine, MachineLink *link,
                     QWidget *parent = nullptr);

    bool zCalibrated() const { return zSet_; }

    // Acciones (también para las pruebas)
    void jog(double dx, double dy, double dz);
    void raiseToToolChange();
    bool probeZ();               ///< mide con la sonda de continuidad
    void setZWithPaper();        ///< fija Z = espesor del papel en la posición actual
    void setPaperThickness(double t);
    double jogStep() const;
    void setJogStep(double s);
    /// Intenta continuar (pregunta si falta fijar Z). Devuelve true si acepta.
    bool tryContinue();

private:
    void sendAll(const std::vector<std::string> &lines, bool *ok = nullptr);
    void refreshPosition();
    void log(const QString &line);

    cam::GcodeFile next_;
    machine::MachineProfile machine_;
    MachineLink *link_;
    bool zSet_ = false;
    bool lastOk_ = true;
    QString lastReply_;

    QLabel *pos_, *simInfo_, *status_;
    QComboBox *step_;
    QDoubleSpinBox *feed_, *paper_;
    QTabWidget *zTabs_;
    QPlainTextEdit *log_;
    QList<QPushButton *> machineButtons_;
};

} // namespace adza::app
