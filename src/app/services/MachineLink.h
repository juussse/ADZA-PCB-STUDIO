// SPDX-License-Identifier: MIT
// Enlace con la máquina. La conexión serie real con GRBL llega en la Etapa G;
// mientras tanto existe una máquina SIMULADA que responde a las mismas
// órdenes (movimientos manuales, sonda, cero de trabajo), para ensayar el
// flujo de cambio de herramienta sin la CNC.
#pragma once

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
    virtual bool inAlarm() const = 0;

signals:
    void response(const QString &line, const QString &reply, bool ok);
    void positionChanged();
};

/// Máquina simulada. Supone una placa plana: la superficie del cobre está a
/// una Z de máquina fija; al «cambiar de herramienta» la punta queda más alta
/// o más baja (otra longitud), así que el cero Z deja de valer hasta medirlo.
class SimulatedMachineLink : public MachineLink {
    Q_OBJECT
public:
    explicit SimulatedMachineLink(QObject *parent = nullptr);

    bool isConnected() const override { return true; }
    bool isSimulated() const override { return true; }
    QString name() const override { return QStringLiteral("Máquina simulada"); }
    void send(const QString &line) override;
    QVector3D workPosition() const override;
    bool inAlarm() const override { return alarm_; }

    /// Monta una herramienta `lengthDelta` mm más larga (negativa = más corta).
    void simulateToolChange(double lengthDelta);
    /// Z de trabajo a la que está realmente la superficie (0 si el cero es correcto).
    double surfaceWorkZ() const;
    /// Distancia real de la punta a la superficie (lo que en la máquina se
    /// notaría con el papel o la sonda).
    double tipGap() const { return mpos_.z() - surfaceM_; }
    /// Espesor de la placa de contacto colocada (0 = se toca el cobre).
    void setContactPlate(double t) { plate_ = t; }
    void clearAlarm() { alarm_ = false; }

private:
    bool handle(const QString &line, QString &reply);

    QVector3D mpos_{0, 0, -40};      // posición de máquina
    QVector3D wco_{0, 0, -50};       // origen de trabajo (máquina)
    double surfaceM_ = -50;          // Z de máquina de la superficie con la herramienta montada
    double plate_ = 0;
    bool relative_ = false;
    bool alarm_ = false;
};

} // namespace adza::app
