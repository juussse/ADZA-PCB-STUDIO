// SPDX-License-Identifier: MIT
// Enlace con la máquina. La conexión serie real con GRBL llega en la Etapa G;
// mientras tanto existe una máquina SIMULADA que responde a las mismas
// órdenes (movimientos manuales, sonda, cero de trabajo), para ensayar el
// flujo de cambio de herramienta sin la CNC.
#pragma once

#include "machine/MachineProfile.h"
#include "sim/VirtualCnc.h"
#include "calib/ProbeRoutines.h"

#include <QObject>
#include <QString>
#include <QVector3D>

namespace adza::app {

class MachineLink : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual bool isConnected() const = 0;
    virtual bool isSimulated() const { return false; }
    virtual QString name() const = 0;
    /// Envía una línea (orden de GRBL). La respuesta llega por `response`.
    virtual void send(const QString &line) = 0;
    /// Posición en el sistema de trabajo (G54), mm.
    virtual QVector3D workPosition() const = 0;
    /// Origen de trabajo G54 en coordenadas de máquina (WCO = MPos − WPos).
    virtual QVector3D workOffset() const = 0;
    virtual bool inAlarm() const = 0;

signals:
    void response(const QString &line, const QString &reply, bool ok);
    void positionChanged();
};

/// Máquina simulada sobre sim::VirtualCnc: placa «real» (que puede estar
/// desplazada, girada, inclinada u ondulada y tener agujeros), herramienta
/// de longitud variable y sondas de continuidad o 3D.
class SimulatedMachineLink : public MachineLink {
    Q_OBJECT
public:
    explicit SimulatedMachineLink(QObject *parent = nullptr);

    bool isConnected() const override { return true; }
    bool isSimulated() const override { return true; }
    QString name() const override { return QStringLiteral("Máquina simulada"); }
    void send(const QString &line) override;
    QVector3D workPosition() const override;
    QVector3D workOffset() const override;
    bool inAlarm() const override { return cnc_.alarm(); }

    /// Monta una herramienta `lengthDelta` mm más larga (negativa = más corta).
    void simulateToolChange(double lengthDelta);
    /// Z de trabajo a la que está realmente la superficie bajo la punta (0 si el cero es correcto).
    double surfaceWorkZ() const;
    /// Distancia real de la punta a la superficie (lo que en la máquina se
    /// notaría con el papel o la sonda).
    double tipGap() const { return cnc_.tipGap(); }
    /// Espesor de la placa de contacto colocada (0 = se toca el cobre).
    void setContactPlate(double t) { cnc_.setContactPlate(t); }
    void clearAlarm() { cnc_.clearAlarm(); }

    /// Monta el palpador de la sonda (3D: bola; continuidad: la herramienta).
    /// La sonda 3D es más larga que la herramienta: el cero Z no le vale.
    void mountProbe(const machine::ProbeConfig &probe);
    /// Vuelve a montar la herramienta de corte.
    void mountTool();
    /// Placa tal como está en la máquina (para ensayar la calibración).
    void setWorld(const sim::VirtualWorld &w);
    const sim::VirtualCnc &cnc() const { return cnc_; }
    sim::VirtualCnc &cnc() { return cnc_; }

private:
    sim::VirtualCnc cnc_;
    double toolExtra_ = 0;    ///< longitud de la herramienta de corte montada
};

/// Las rutinas de calibración (síncronas) sobre un enlace con la máquina. Con
/// la máquina simulada la respuesta llega dentro de send(); el enlace serie
/// de la Etapa G esperará la respuesta de GRBL.
class LinkGrblIO : public calib::GrblIO {
public:
    explicit LinkGrblIO(MachineLink *link) : link_(link) {}
    calib::GrblReply send(const std::string &line) override;

private:
    MachineLink *link_;
};

} // namespace adza::app
