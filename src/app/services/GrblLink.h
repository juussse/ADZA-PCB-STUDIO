// SPDX-License-Identifier: MIT
// Etapa G: conexión con GRBL 1.1 por el puerto serie.
//
// * GrblTransport: lo que mueve los bytes. SerialTransport usa Qt Serial Port
//   (si se compiló con él); EmulatorTransport habla con el emulador de GRBL
//   (grbl::Emulator) para ensayar sin la máquina.
// * GrblMachineLink: el protocolo. Al conectar espera el saludo de GRBL (si
//   no llega, envía un reinicio), lee $$ y $# y pide el estado con «?» cinco
//   veces por segundo. Las líneas salen por conteo de caracteres (búfer de
//   GRBL lleno pero sin desbordar) y cada respuesta se asigna, en orden, a su
//   línea. Una alarma, un reinicio inesperado o la desconexión hacen fallar
//   todas las líneas pendientes (el envío de un programa se detiene).
//
// Seguridad: «Detener» hace retención de avance, espera a que la máquina se
// pare (Hold:0) y solo entonces reinicia GRBL; así no se pierde la posición.
#pragma once

#include "MachineLink.h"
#include "grbl/GrblEmulator.h"
#include "grbl/GrblProtocol.h"
#include "grbl/GrblStreamer.h"

#include <QByteArray>
#include <QHash>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <map>
#include <memory>

namespace adza::app {

/// Transporte de bytes hacia GRBL.
class GrblTransport : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    virtual QString description() const = 0;
    virtual bool open(QString *error) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    virtual void write(const QByteArray &data) = 0;
    /// ¿Es el emulador (no una máquina real)?
    virtual bool isEmulated() const { return false; }

signals:
    void received(const QByteArray &data);
    /// Error que cierra la conexión (cable desconectado, puerto ocupado…).
    void failed(const QString &reason);
};

/// Emulador de GRBL en el propio programa (sin máquina).
class EmulatorTransport : public GrblTransport {
    Q_OBJECT
public:
    explicit EmulatorTransport(const machine::MachineProfile &profile, QObject *parent = nullptr);
    QString description() const override { return QStringLiteral("Emulador GRBL (sin máquina)"); }
    bool open(QString *error) override;
    void close() override;
    bool isOpen() const override { return open_; }
    void write(const QByteArray &data) override;
    bool isEmulated() const override { return true; }
    grbl::Emulator &emulator() { return emu_; }
    /// Ensayo acelerado (2 = el doble de rápido).
    void setTimeScale(double f) { emu_.setTimeScale(f); }
    /// Simula que la placa no saluda al abrir el puerto (solo responde tras un reinicio).
    void setSilentOnOpen(bool on) { silent_ = on; }
    /// Simula la desconexión del cable.
    void simulateUnplug();

private:
    void flush();
    grbl::Emulator emu_;
    QTimer timer_;
    QElapsedTimer clock_;
    bool open_ = false, silent_ = false;
};

/// Puerto serie real (Qt Serial Port). Solo si se compiló con el módulo.
class SerialTransport : public GrblTransport {
    Q_OBJECT
public:
    SerialTransport(const QString &portName, int baud, QObject *parent = nullptr);
    ~SerialTransport() override;
    QString description() const override;
    bool open(QString *error) override;
    void close() override;
    bool isOpen() const override;
    void write(const QByteArray &data) override;

private:
    struct Impl;
    std::unique_ptr<Impl> d_;
};

/// ¿Se compiló con Qt Serial Port?
bool serialPortSupported();

struct SerialPortInfo {
    QString name;          ///< COM3, /dev/ttyUSB0…
    QString description;   ///< fabricante y descripción del adaptador
    bool likelyCnc = false;///< CH340, FTDI, Arduino… (las placas GRBL habituales)
};
QList<SerialPortInfo> availableSerialPorts();

/// Máquina con GRBL 1.1 (real o emulada).
class GrblMachineLink : public MachineLink {
    Q_OBJECT
public:
    /// Toma la propiedad del transporte.
    explicit GrblMachineLink(GrblTransport *transport, QObject *parent = nullptr);
    ~GrblMachineLink() override;

    // --- MachineLink ---------------------------------------------------------
    bool isConnected() const override { return connected_; }
    bool isSimulated() const override { return false; }
    QString name() const override;
    void send(const QString &line) override;
    QVector3D workPosition() const override;
    QVector3D workOffset() const override;
    bool inAlarm() const override { return status_.state == grbl::MachineState::Alarm; }
    bool sendSync(const QString &line, QString *reply, int timeoutMs = 120000) override;
    bool canAccept(int length) const override;
    QString stateText() const override;
    bool isIdle() const override;
    quint64 statusSerial() const override { return statusSerial_; }
    bool spindleRunning() const override;
    void stopMotion() override { safeStop(); }
    void realtime(unsigned char c) override;

    // --- Conexión ------------------------------------------------------------
    /// Abre el puerto, espera el saludo de GRBL y lee $$ y $#. false con el motivo en lastError().
    bool connectMachine(int timeoutMs = 3000);
    void disconnectMachine();
    QString lastError() const { return error_; }
    QString version() const { return version_; }
    GrblTransport *transport() const { return transport_; }
    bool isEmulated() const { return transport_->isEmulated(); }

    // --- Estado ----------------------------------------------------------------
    const grbl::Status &status() const { return status_; }
    QVector3D machinePosition() const;
    /// La máquina está en movimiento o con órdenes pendientes.
    bool busy() const;
    /// Espera a que la máquina quede en reposo (con un informe de estado posterior a la llamada).
    bool waitIdle(int timeoutMs = 120000);
    void setPollInterval(int ms);

    // --- Ajustes $$ --------------------------------------------------------------
    const std::map<int, double> &settings() const { return settings_; }
    bool readSettings(int timeoutMs = 5000);
    /// Escribe $id=valor (solo en reposo y sin programa en curso).
    bool writeSetting(int id, double value, QString *error = nullptr);

    // --- Tiempo real ---------------------------------------------------------------
    void feedHold();
    void cycleStart();
    void softReset();
    void jogCancel();
    /// Retención de avance, espera a que se detenga y reinicia GRBL (sin ALARM:3).
    void safeStop(int timeoutMs = 4000);
    /// Líneas pendientes de respuesta (en vuelo + en cola).
    int pendingLines() const { return static_cast<int>(streamer_.inFlight() + streamer_.queued()); }

signals:
    void connectionChanged(bool connected);
    void alarmRaised(int code, const QString &text);
    /// Línea cruda recibida o enviada (consola en modo detallado).
    void traffic(const QString &line, bool outgoing);
    /// Interno: terminó la línea con la etiqueta `tag`.
    void lineFinished(long long tag, bool ok, const QString &reply);

private:
    void onReceived(const QByteArray &data);
    void handleLine(const QString &line);
    void pump();
    void failPending(const QString &why);
    void poll();
    void finishHead(bool ok, const QString &tail);
    void updateWco();
    void lost(const QString &why);
    long long enqueue(const QString &line);

    struct PendingResult {
        bool done = false, ok = false;
        QString reply;
    };
    QHash<long long, PendingResult> waiters_;   ///< órdenes síncronas esperando respuesta
    QHash<long long, QString> original_;        ///< texto original de cada línea pendiente
    bool consoleStatus_ = false;                ///< «?» pedido desde la consola
    bool expectReset_ = false;

    GrblTransport *transport_;
    grbl::Streamer streamer_{127};   // 128 bytes de GRBL, con un byte de margen
    QByteArray rxBuffer_;
    QString accumulated_;            ///< líneas recibidas para la orden en curso ([PRB:…], $N=…, [G54:…])
    long long nextTag_ = 1;
    bool connected_ = false;
    bool welcomed_ = false;
    QString version_, error_;
    grbl::Status status_;
    quint64 statusSerial_ = 0;
    double wco_[3] = {0, 0, 0};
    bool wcoKnown_ = false;
    double g54_[3] = {0, 0, 0}, g92_[3] = {0, 0, 0}, tlo_ = 0;
    std::map<int, double> settings_;
    QTimer poll_;
    bool alarmAfterWelcome_ = false;
};

} // namespace adza::app
