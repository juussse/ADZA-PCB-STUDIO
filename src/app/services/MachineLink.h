// SPDX-License-Identifier: MIT
// Enlace con la máquina. Dos implementaciones con la misma interfaz:
//   * SimulatedMachineLink: máquina SIMULADA que responde al momento (ensayo
//     del flujo completo sin la CNC);
//   * GrblMachineLink (GrblLink.h, Etapa G): GRBL 1.1 real por el puerto
//     serie, o el emulador de GRBL por bytes.
#pragma once

#include "machine/MachineProfile.h"
#include "sim/VirtualCnc.h"
#include "calib/ProbeRoutines.h"

#include <QElapsedTimer>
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

    /// Envía una línea y espera su respuesta (y, si mueve la máquina, a que
    /// termine el movimiento). Para la calibración y los ceros de trabajo.
    /// `reply` recibe todo lo que contestó GRBL para esa línea.
    virtual bool sendSync(const QString &line, QString *reply, int timeoutMs = 120000);
    /// ¿Saldría ya una línea de `length` caracteres sin quedar en cola? (envío de programas)
    virtual bool canAccept(int length) const
    {
        Q_UNUSED(length);
        return true;
    }
    /// Estado de la máquina para la interfaz («En reposo», «ALARMA», …).
    virtual QString stateText() const { return inAlarm() ? QStringLiteral("ALARMA") : QStringLiteral("En reposo"); }
    /// La máquina está quieta y sin órdenes pendientes.
    virtual bool isIdle() const { return !inAlarm(); }
    /// Número de informes de estado recibidos (0 en la simulada).
    virtual quint64 statusSerial() const { return 0; }
    virtual bool spindleRunning() const { return false; }
    /// Detiene lo que esté haciendo la máquina de forma segura (fin de un envío).
    virtual void stopMotion() { send(QStringLiteral("M5")); }
    /// Orden de tiempo real (!, ~, ajustes de avance…). Sin efecto en la simulada.
    virtual void realtime(unsigned char c) { Q_UNUSED(c); }

signals:
    void response(const QString &line, const QString &reply, bool ok);
    void positionChanged();
    /// Cambió el estado (reposo, trabajando, pausa, alarma) o la conexión.
    void stateChanged();
    /// Mensaje de la máquina que no responde a ninguna orden ([MSG:…], alarmas).
    void message(const QString &text);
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
    bool spindleRunning() const override { return cnc_.spindleOn(); }
    /// Órdenes síncronas (calibración, cero Z, sondeos, ir a un punto): con un factor de tiempo,
    /// el movimiento dura lo que en la máquina (su F; los G0 a la velocidad máxima) dividido por
    /// el factor, y mientras tanto la posición avanza (en '?', workPosition() y positionChanged).
    bool sendSync(const QString &line, QString *reply, int timeoutMs = 120000) override;
    QString stateText() const override;
    bool isIdle() const override { return !moving_ && !inAlarm(); }
    /// Detiene el movimiento en curso donde esté (y para el husillo).
    void stopMotion() override;

    /// Factor de tiempo del ensayo (el de «Simulación: ×N» de Dispositivo): 1 = tiempo real,
    /// 0 = al instante. Con `setForceInstant(true)` (pruebas) siempre al instante.
    void setTimeFactor(double f) { timeFactor_ = std::max(0.0, f); }
    double timeFactor() const { return forceInstant_ ? 0.0 : timeFactor_; }
    static void setForceInstant(bool on) { forceInstant_ = on; }
    /// Velocidades de los G0 (mm/min; las máximas del perfil).
    void setRapidRates(double xy, double z)
    {
        rapidXY_ = std::max(1.0, xy);
        rapidZ_ = std::max(1.0, z);
    }
    /// Hay un movimiento en curso (solo con factor de tiempo).
    bool moving() const { return moving_; }
    /// Duración (ms de reloj) del último movimiento reproducido en el tiempo.
    double lastMotionMs() const { return lastMotionMs_; }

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
    /// Posición de máquina en este instante (interpolada si hay un movimiento en curso).
    void machinePosition(double &x, double &y, double &z) const;
    /// Reproduce en el tiempo el último movimiento de `cnc_`. Devuelve false si se detuvo antes.
    bool playMotion();

    sim::VirtualCnc cnc_;
    double toolExtra_ = 0;    ///< longitud de la herramienta de corte montada
    double timeFactor_ = 0;
    static inline bool forceInstant_ = false;
    double rapidXY_ = 1000, rapidZ_ = 300;
    bool moving_ = false, abort_ = false;
    sim::VirtualCnc::Motion play_;
    double playMs_ = 0, lastMotionMs_ = 0;
    QElapsedTimer playClock_;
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
