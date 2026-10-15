// SPDX-License-Identifier: MIT
#include "GrblLink.h"

#include <QCoreApplication>
#include <QEventLoop>
#include <QHash>
#include <QPointer>

#ifdef ADZA_HAVE_SERIALPORT
#include <QSerialPort>
#include <QSerialPortInfo>
#endif

#include <cmath>
#include <functional>

namespace adza::app {

namespace {

/// Espera (procesando eventos) a que se cumpla `cond` o pase `ms`.
bool waitUntil(const std::function<bool()> &cond, int ms, const std::function<void()> &every = {})
{
    QElapsedTimer t;
    t.start();
    qint64 lastTick = -1000;
    while (!cond()) {
        if (t.elapsed() >= ms)
            return false;
        if (every && t.elapsed() - lastTick >= 50) {
            lastTick = t.elapsed();
            every();
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 10);
    }
    return true;
}

sim::VirtualCnc emulatorMachine()
{
    // La misma mesa que la máquina simulada: placa grande y plana alrededor del origen
    sim::VirtualWorld w;
    w.width = 200;
    w.height = 150;
    w.cornerX = -20;
    w.cornerY = -20;
    w.surfaceZ = -50;
    sim::VirtualCnc c(w);
    c.setMachinePosition(0, 0, -40);
    c.setWorkOffset(0, 0, -50);
    return c;
}

} // namespace

// ===========================================================================
// Emulador
// ===========================================================================
EmulatorTransport::EmulatorTransport(const machine::MachineProfile &profile, QObject *parent)
    : GrblTransport(parent), emu_(profile, emulatorMachine())
{
    timer_.setInterval(10);
    connect(&timer_, &QTimer::timeout, this, [this] {
        const double dt = clock_.restart() / 1000.0;
        emu_.advance(dt);
        flush();
    });
}

bool EmulatorTransport::open(QString *)
{
    open_ = true;
    clock_.start();
    timer_.start();
    if (!silent_)
        emu_.powerOn();
    QMetaObject::invokeMethod(this, &EmulatorTransport::flush, Qt::QueuedConnection);
    return true;
}

void EmulatorTransport::close()
{
    open_ = false;
    timer_.stop();
}

void EmulatorTransport::write(const QByteArray &data)
{
    if (!open_)
        return;
    emu_.receive(data.toStdString());
    QMetaObject::invokeMethod(this, &EmulatorTransport::flush, Qt::QueuedConnection);
}

void EmulatorTransport::flush()
{
    if (!open_)
        return;
    const std::string out = emu_.takeOutput();
    if (!out.empty())
        emit received(QByteArray::fromStdString(out));
}

void EmulatorTransport::simulateUnplug()
{
    close();
    emit failed(QStringLiteral("se perdió la conexión con el puerto (cable desconectado)"));
}

// ===========================================================================
// Puerto serie
// ===========================================================================
struct SerialTransport::Impl {
    QString name;
    int baud = 115200;
#ifdef ADZA_HAVE_SERIALPORT
    QSerialPort port;
#endif
};

SerialTransport::SerialTransport(const QString &portName, int baud, QObject *parent)
    : GrblTransport(parent), d_(std::make_unique<Impl>())
{
    d_->name = portName;
    d_->baud = baud;
#ifdef ADZA_HAVE_SERIALPORT
    connect(&d_->port, &QSerialPort::readyRead, this, [this] { emit received(d_->port.readAll()); });
    connect(&d_->port, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
        if (e == QSerialPort::ResourceError || e == QSerialPort::PermissionError || e == QSerialPort::DeviceNotFoundError) {
            const QString why = d_->port.errorString();
            if (d_->port.isOpen())
                d_->port.close();
            emit failed(why);
        }
    });
#endif
}

SerialTransport::~SerialTransport()
{
    close();
}

QString SerialTransport::description() const
{
    return QStringLiteral("%1 a %2 baudios").arg(d_->name).arg(d_->baud);
}

bool SerialTransport::open(QString *error)
{
#ifdef ADZA_HAVE_SERIALPORT
    d_->port.setPortName(d_->name);
    d_->port.setBaudRate(d_->baud);
    d_->port.setDataBits(QSerialPort::Data8);
    d_->port.setParity(QSerialPort::NoParity);
    d_->port.setStopBits(QSerialPort::OneStop);
    d_->port.setFlowControl(QSerialPort::NoFlowControl);
    if (!d_->port.open(QIODevice::ReadWrite)) {
        if (error)
            *error = QStringLiteral("No se pudo abrir %1: %2").arg(d_->name, d_->port.errorString());
        return false;
    }
    // Muchas placas GRBL (Arduino, CH340) se reinician al activar DTR y saludan a los ~2 s
    d_->port.setDataTerminalReady(true);
    d_->port.clear();
    return true;
#else
    if (error)
        *error = QStringLiteral("Este programa se compiló sin el módulo Qt Serial Port: instálelo con el "
                                "Qt Maintenance Tool (Qt %1 → Additional Libraries → Qt Serial Port) y vuelva a "
                                "compilar.")
                     .arg(QStringLiteral(QT_VERSION_STR));
    return false;
#endif
}

void SerialTransport::close()
{
#ifdef ADZA_HAVE_SERIALPORT
    if (d_->port.isOpen())
        d_->port.close();
#endif
}

bool SerialTransport::isOpen() const
{
#ifdef ADZA_HAVE_SERIALPORT
    return d_->port.isOpen();
#else
    return false;
#endif
}

void SerialTransport::write(const QByteArray &data)
{
#ifdef ADZA_HAVE_SERIALPORT
    if (d_->port.isOpen())
        d_->port.write(data);
#else
    Q_UNUSED(data);
#endif
}

bool serialPortSupported()
{
#ifdef ADZA_HAVE_SERIALPORT
    return true;
#else
    return false;
#endif
}

QList<SerialPortInfo> availableSerialPorts()
{
    QList<SerialPortInfo> out;
#ifdef ADZA_HAVE_SERIALPORT
    for (const QSerialPortInfo &p : QSerialPortInfo::availablePorts()) {
        SerialPortInfo i;
        i.name = p.portName();
        QStringList d;
        if (!p.manufacturer().isEmpty())
            d << p.manufacturer();
        if (!p.description().isEmpty() && p.description() != p.manufacturer())
            d << p.description();
        i.description = d.join(QStringLiteral(" · "));
        const quint16 vid = p.hasVendorIdentifier() ? p.vendorIdentifier() : 0;
        const QString all = (p.description() + p.manufacturer()).toLower();
        i.likelyCnc = vid == 0x1A86 || vid == 0x0403 || vid == 0x2341 || vid == 0x10C4 || vid == 0x2A03
                      || all.contains(QLatin1String("ch340")) || all.contains(QLatin1String("arduino"))
                      || all.contains(QLatin1String("usb-serial")) || all.contains(QLatin1String("usb serial"));
        out << i;
    }
    std::stable_sort(out.begin(), out.end(), [](const SerialPortInfo &a, const SerialPortInfo &b) {
        return a.likelyCnc && !b.likelyCnc;
    });
#endif
    return out;
}

// ===========================================================================
// Enlace GRBL
// ===========================================================================
GrblMachineLink::GrblMachineLink(GrblTransport *transport, QObject *parent) : MachineLink(parent), transport_(transport)
{
    transport_->setParent(this);
    connect(transport_, &GrblTransport::received, this, &GrblMachineLink::onReceived);
    connect(transport_, &GrblTransport::failed, this, [this](const QString &why) { lost(why); });
    poll_.setInterval(200);
    connect(&poll_, &QTimer::timeout, this, &GrblMachineLink::poll);
    connect(this, &GrblMachineLink::lineFinished, this, [this](long long tag, bool ok, const QString &reply) {
        if (waiters_.contains(tag))
            waiters_[tag] = {true, ok, reply};
    });
}

GrblMachineLink::~GrblMachineLink()
{
    poll_.stop();
    if (transport_->isOpen())
        transport_->close();
}

QString GrblMachineLink::name() const
{
    return QStringLiteral("GRBL %1 · %2").arg(version_.isEmpty() ? QStringLiteral("?") : version_, transport_->description());
}

bool GrblMachineLink::connectMachine(int timeoutMs)
{
    if (connected_)
        return true;
    error_.clear();
    welcomed_ = false;
    alarmAfterWelcome_ = false;
    rxBuffer_.clear();
    status_ = grbl::Status{};
    wcoKnown_ = false;
    settings_.clear();
    QString err;
    if (!transport_->open(&err)) {
        error_ = err;
        return false;
    }
    // 1) Saludo al abrir (las placas que se reinician con DTR); 2) si no, reinicio por software
    if (!waitUntil([this] { return welcomed_; }, timeoutMs)) {
        transport_->write(QByteArray(1, grbl::kSoftReset));
        if (!waitUntil([this] { return welcomed_; }, 2500)) {
            transport_->close();
            error_ = QStringLiteral("El puerto se abrió, pero no contesta como GRBL. Compruebe que es el puerto de la "
                                    "CNC, la velocidad (%1) y que la máquina está encendida.")
                         .arg(transport_->description());
            return false;
        }
    }
    connected_ = true;
    poll_.start();
    poll();
    emit connectionChanged(true);
    emit stateChanged();
    // Ajustes y orígenes (se admiten también en alarma)
    QString r;
    if (!sendSync(QStringLiteral("$$"), &r, 5000))
        emit message(QStringLiteral("No se pudieron leer los ajustes ($$): %1").arg(r));
    if (!sendSync(QStringLiteral("$#"), &r, 5000))
        emit message(QStringLiteral("No se pudieron leer los orígenes ($#): %1").arg(r));
    waitUntil([this] { return statusSerial_ > 0; }, 1500);
    return connected_;
}

void GrblMachineLink::disconnectMachine()
{
    poll_.stop();
    if (connected_)
        failPending(QStringLiteral("desconectado"));
    transport_->close();
    const bool was = connected_;
    connected_ = false;
    status_.state = grbl::MachineState::Unknown;
    if (was) {
        emit connectionChanged(false);
        emit stateChanged();
    }
}

void GrblMachineLink::lost(const QString &why)
{
    poll_.stop();
    const bool was = connected_;
    connected_ = false;
    error_ = why;
    status_.state = grbl::MachineState::Unknown;
    failPending(QStringLiteral("conexión perdida: %1").arg(why));
    if (was) {
        emit message(QStringLiteral("Conexión perdida con la máquina: %1").arg(why));
        emit connectionChanged(false);
        emit stateChanged();
    }
}

void GrblMachineLink::poll()
{
    if (connected_ && transport_->isOpen())
        transport_->write(QByteArray(1, grbl::kStatusQuery));
}

void GrblMachineLink::setPollInterval(int ms)
{
    poll_.setInterval(std::max(20, ms));
}

void GrblMachineLink::realtime(unsigned char c)
{
    if (!transport_->isOpen())
        return;
    transport_->write(QByteArray(1, static_cast<char>(c)));
    if (c == static_cast<unsigned char>(grbl::kSoftReset)) {
        // GRBL vacía su búfer: lo pendiente ya no se ejecutará
        failPending(QStringLiteral("reinicio de GRBL (Ctrl-X)"));
        welcomed_ = false;
    }
}

void GrblMachineLink::feedHold() { realtime(grbl::kFeedHold); }
void GrblMachineLink::cycleStart() { realtime(grbl::kCycleStart); }
void GrblMachineLink::softReset() { realtime(static_cast<unsigned char>(grbl::kSoftReset)); }
void GrblMachineLink::jogCancel() { realtime(grbl::kJogCancel); }

void GrblMachineLink::send(const QString &line)
{
    // Órdenes de tiempo real escritas como texto (consola, JobSender)
    if (line.size() == 1 && grbl::isRealtime(static_cast<unsigned char>(line.at(0).unicode() & 0xFF))) {
        const auto c = static_cast<unsigned char>(line.at(0).unicode() & 0xFF);
        if (c == '?')
            consoleStatus_ = true;
        realtime(c);
        return;
    }
    enqueue(line);
}

long long GrblMachineLink::enqueue(const QString &line)
{
    const long long tag = nextTag_++;
    if (!connected_) {
        emit response(line, QStringLiteral("sin conexión con la máquina"), false);
        emit lineFinished(tag, false, QStringLiteral("sin conexión con la máquina"));
        return tag;
    }
    const std::string clean = grbl::cleanLine(line.toStdString());
    if (clean.empty()) {
        emit response(line, QStringLiteral("ok"), true);
        emit lineFinished(tag, true, QStringLiteral("ok"));
        return tag;
    }
    if (static_cast<int>(clean.size()) > grbl::kMaxLineLength) {
        const QString r = QString::fromStdString(grbl::describe("error:11"));
        emit response(line, r, false);
        emit lineFinished(tag, false, r);
        return tag;
    }
    original_.insert(tag, line);
    streamer_.push(clean, tag);
    pump();
    return tag;
}

void GrblMachineLink::pump()
{
    if (!transport_->isOpen())
        return;
    for (const auto &it : streamer_.take()) {
        transport_->write(QByteArray::fromStdString(it.line + "\n"));
        emit traffic(QString::fromStdString(it.line), true);
    }
}

bool GrblMachineLink::canAccept(int length) const
{
    return connected_ && streamer_.wouldSendNow(length);
}

void GrblMachineLink::onReceived(const QByteArray &data)
{
    rxBuffer_.append(data);
    for (;;) {
        const int nl = rxBuffer_.indexOf('\n');
        if (nl < 0)
            break;
        QByteArray l = rxBuffer_.left(nl);
        rxBuffer_.remove(0, nl + 1);
        while (!l.isEmpty() && (l.endsWith('\r') || l.endsWith(' ')))
            l.chop(1);
        if (!l.isEmpty())
            handleLine(QString::fromLatin1(l));
    }
    // Una línea larguísima sin salto: basura (velocidad equivocada)
    if (rxBuffer_.size() > 4096)
        rxBuffer_.clear();
}

void GrblMachineLink::updateWco()
{
    if (wcoKnown_)
        return;
    for (int k = 0; k < 3; ++k)
        wco_[k] = g54_[k] + g92_[k];
    wco_[2] += tlo_;
}

void GrblMachineLink::finishHead(bool ok, const QString &tail)
{
    const auto it = streamer_.acknowledge();
    if (!it) {
        accumulated_.clear();
        return;   // respuesta sin orden pendiente (p. ej. tras un reinicio)
    }
    const QString reply = accumulated_ + tail;
    accumulated_.clear();
    const QString line = original_.take(it->tag);
    emit response(line, reply, ok);
    emit lineFinished(it->tag, ok, reply);
    pump();
}

void GrblMachineLink::failPending(const QString &why)
{
    const auto items = streamer_.clear();
    accumulated_.clear();
    for (const auto &it : items) {
        const QString line = original_.take(it.tag);
        emit response(line, why, false);
        emit lineFinished(it.tag, false, why);
    }
}

void GrblMachineLink::handleLine(const QString &qline)
{
    const std::string l = qline.toStdString();
    const grbl::LineKind kind = grbl::classify(l);
    if (kind != grbl::LineKind::Status)
        emit traffic(qline, false);
    switch (kind) {
    case grbl::LineKind::Status: {
        grbl::Status s;
        if (!grbl::parseStatus(l, s))
            return;
        if (s.hasWco) {
            std::copy(s.wco, s.wco + 3, wco_);
            wcoKnown_ = true;
        }
        if (s.hasMPos && !s.hasWPos)
            for (int k = 0; k < 3; ++k)
                s.wpos[k] = s.mpos[k] - wco_[k];
        else if (s.hasWPos && !s.hasMPos)
            for (int k = 0; k < 3; ++k)
                s.mpos[k] = s.wpos[k] + wco_[k];
        s.hasMPos = s.hasWPos = true;
        std::copy(wco_, wco_ + 3, s.wco);
        if (!s.hasOverrides) {
            s.ovFeed = status_.ovFeed, s.ovRapid = status_.ovRapid, s.ovSpindle = status_.ovSpindle;
            s.hasOverrides = status_.hasOverrides;
        }
        const bool changed = s.state != status_.state || s.subState != status_.subState;
        status_ = s;
        ++statusSerial_;
        if (consoleStatus_) {
            consoleStatus_ = false;
            emit response(QStringLiteral("?"), qline, true);
        }
        emit positionChanged();
        if (changed)
            emit stateChanged();
        return;
    }
    case grbl::LineKind::Ok:
        finishHead(true, QStringLiteral("ok"));
        return;
    case grbl::LineKind::Error:
        finishHead(false, QString::fromStdString(grbl::describe(l)));
        return;
    case grbl::LineKind::Alarm: {
        const int code = grbl::codeOf(l);
        const QString text = QString::fromStdString(grbl::describe(l));
        status_.state = grbl::MachineState::Alarm;
        failPending(text);
        emit alarmRaised(code, QString::fromStdString(grbl::alarmText(code)));
        emit message(QStringLiteral("ALARMA %1: %2").arg(code).arg(QString::fromStdString(grbl::alarmText(code))));
        emit stateChanged();
        return;
    }
    case grbl::LineKind::Welcome: {
        const bool unexpected = connected_ && welcomed_ && !expectReset_;
        version_ = QString::fromStdString(grbl::welcomeVersion(l));
        welcomed_ = true;
        expectReset_ = false;
        if (unexpected) {
            failPending(QStringLiteral("GRBL se reinició por su cuenta (¿corte de alimentación o del USB?)"));
            emit message(QStringLiteral("GRBL se reinició por su cuenta: compruebe la posición y el cero antes de seguir."));
        }
        return;
    }
    case grbl::LineKind::Setting: {
        int id = 0;
        double v = 0;
        if (grbl::parseSetting(l, id, v))
            settings_[id] = v;
        break;
    }
    case grbl::LineKind::Feedback:
    case grbl::LineKind::Probe: {
        std::string nm;
        double v[3];
        int n = 0;
        if (grbl::parseCoordinate(l, nm, v, n)) {
            if (nm == "G54" && n == 3)
                std::copy(v, v + 3, g54_), updateWco();
            else if (nm == "G92" && n == 3)
                std::copy(v, v + 3, g92_), updateWco();
            else if (nm == "TLO" && n >= 1)
                tlo_ = v[0], updateWco();
        }
        if (l.rfind("[MSG:", 0) == 0 && l.find("unlock") != std::string::npos)
            status_.state = grbl::MachineState::Alarm;   // tras el saludo: bloqueada hasta $X o $H
        break;
    }
    default:
        break;
    }
    // Líneas informativas: acompañan a la respuesta de la orden en curso o se avisan aparte
    if (streamer_.inFlight() > 0)
        accumulated_ += qline + QLatin1Char('\n');
    else if (kind != grbl::LineKind::Setting)
        emit message(qline);
}

QVector3D GrblMachineLink::workPosition() const
{
    return QVector3D(static_cast<float>(status_.wpos[0]), static_cast<float>(status_.wpos[1]),
                     static_cast<float>(status_.wpos[2]));
}

QVector3D GrblMachineLink::machinePosition() const
{
    return QVector3D(static_cast<float>(status_.mpos[0]), static_cast<float>(status_.mpos[1]),
                     static_cast<float>(status_.mpos[2]));
}

QVector3D GrblMachineLink::workOffset() const
{
    return QVector3D(static_cast<float>(wco_[0]), static_cast<float>(wco_[1]), static_cast<float>(wco_[2]));
}

QString GrblMachineLink::stateText() const
{
    if (!connected_)
        return QStringLiteral("Sin conexión");
    if (status_.state == grbl::MachineState::Unknown)
        return QStringLiteral("Conectando…");
    return QString::fromStdString(grbl::stateName(status_.state, status_.subState));
}

bool GrblMachineLink::isIdle() const
{
    return connected_ && status_.state == grbl::MachineState::Idle && streamer_.idle();
}

bool GrblMachineLink::busy() const
{
    using S = grbl::MachineState;
    return !streamer_.idle() || status_.state == S::Run || status_.state == S::Jog || status_.state == S::Hold
           || status_.state == S::Home;
}

bool GrblMachineLink::spindleRunning() const
{
    return connected_ && status_.hasFeed && status_.spindle > 0;
}

bool GrblMachineLink::waitIdle(int timeoutMs)
{
    if (!connected_)
        return false;
    const quint64 s0 = statusSerial_;
    poll();
    return waitUntil(
               [this, s0] {
                   return !connected_ || status_.state == grbl::MachineState::Alarm
                          || (statusSerial_ > s0 && status_.state == grbl::MachineState::Idle && streamer_.idle());
               },
               timeoutMs, [this] { poll(); })
           && connected_ && status_.state == grbl::MachineState::Idle;
}

bool GrblMachineLink::sendSync(const QString &line, QString *reply, int timeoutMs)
{
    if (!connected_) {
        if (reply)
            *reply = QStringLiteral("sin conexión con la máquina");
        return false;
    }
    // La etiqueta se conoce antes de enviar: se registra la espera primero
    const long long tag = nextTag_;
    waiters_.insert(tag, {});
    enqueue(line);
    const bool finished = waitUntil([this, tag] { return waiters_.value(tag).done; }, timeoutMs);
    const PendingResult r = waiters_.take(tag);
    if (!finished) {
        feedHold();
        if (reply)
            *reply = QStringLiteral("GRBL no respondió en %1 s a «%2»: retención de avance").arg(timeoutMs / 1000).arg(line);
        return false;
    }
    if (reply)
        *reply = r.reply;
    if (!r.ok)
        return false;
    // Movimientos: se espera a que terminen antes de seguir (la posición debe ser la final)
    if (grbl::isMotion(line.toStdString()) && !waitIdle(timeoutMs)) {
        if (reply)
            *reply += !connected_ ? QStringLiteral("\nconexión perdida: %1").arg(error_)
                                  : QStringLiteral("\nla máquina no quedó en reposo (%1)").arg(stateText());
        return false;
    }
    return true;
}

bool GrblMachineLink::readSettings(int timeoutMs)
{
    QString r;
    return sendSync(QStringLiteral("$$"), &r, timeoutMs);
}

bool GrblMachineLink::writeSetting(int id, double value, QString *error)
{
    if (!isIdle() && !inAlarm()) {
        if (error)
            *error = QStringLiteral("Los ajustes solo se cambian con la máquina en reposo y sin programa en curso.");
        return false;
    }
    QString v = QString::number(value, 'f', 3);
    while (v.contains(QLatin1Char('.')) && (v.endsWith(QLatin1Char('0')) || v.endsWith(QLatin1Char('.'))))
        v.chop(1);
    QString r;
    if (!sendSync(QStringLiteral("$%1=%2").arg(id).arg(v), &r, 5000)) {
        if (error)
            *error = r;
        return false;
    }
    settings_[id] = value;
    return true;
}

void GrblMachineLink::safeStop(int timeoutMs)
{
    if (!connected_)
        return;
    using S = grbl::MachineState;
    // El último informe puede ser anterior al movimiento: siempre se retiene (en
    // reposo GRBL lo ignora) y se espera a un informe nuevo que diga que está quieta.
    if (status_.state == S::Jog)
        jogCancel();
    else
        feedHold();
    const quint64 s0 = statusSerial_;
    waitUntil(
        [this, s0] {
            return !connected_ || (statusSerial_ > s0 + 1
                                   && ((status_.state == S::Hold && status_.subState == 0) || status_.state == S::Idle
                                       || status_.state == S::Alarm));
        },
        timeoutMs, [this] { poll(); });
    expectReset_ = true;
    softReset();
    waitUntil([this] { return welcomed_ || !connected_; }, 2500);
    poll();
}

} // namespace adza::app
