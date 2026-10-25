// SPDX-License-Identifier: MIT
#include "MachineLink.h"

#include <QEventLoop>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace adza::app {

namespace {
sim::VirtualWorld defaultWorld()
{
    // Placa grande y plana alrededor del origen: el cero Z empieza siendo correcto
    sim::VirtualWorld w;
    w.width = 200;
    w.height = 150;
    w.cornerX = -20;
    w.cornerY = -20;
    w.surfaceZ = -50;
    return w;
}
} // namespace

SimulatedMachineLink::SimulatedMachineLink(QObject *parent) : MachineLink(parent), cnc_(defaultWorld())
{
    cnc_.setMachinePosition(0, 0, -40);
    cnc_.setWorkOffset(0, 0, -50);
}

void SimulatedMachineLink::machinePosition(double &x, double &y, double &z) const
{
    x = cnc_.mx(), y = cnc_.my(), z = cnc_.mz();
    if (!moving_ || playMs_ <= 0)
        return;
    const double t = std::clamp(playClock_.nsecsElapsed() / 1e6 / playMs_, 0.0, 1.0);
    x = play_.from[0] + (play_.to[0] - play_.from[0]) * t;
    y = play_.from[1] + (play_.to[1] - play_.from[1]) * t;
    z = play_.from[2] + (play_.to[2] - play_.from[2]) * t;
}

QVector3D SimulatedMachineLink::workPosition() const
{
    double x, y, z;
    machinePosition(x, y, z);
    return QVector3D(static_cast<float>(x - cnc_.wcoX()), static_cast<float>(y - cnc_.wcoY()),
                     static_cast<float>(z - cnc_.wcoZ()));
}

QString SimulatedMachineLink::stateText() const
{
    if (moving_)
        return QStringLiteral("En movimiento");
    return MachineLink::stateText();
}

void SimulatedMachineLink::stopMotion()
{
    if (moving_)
        abort_ = true;
    MachineLink::stopMotion();
}

bool SimulatedMachineLink::playMotion()
{
    const auto &m = cnc_.lastMotion();
    const double factor = timeFactor();
    lastMotionMs_ = 0;
    if (!m.moved || factor <= 0)
        return true;
    // Lo que tardaría la máquina: G0 a la velocidad máxima de cada eje (el más lento manda);
    // G1, G38.x y $J= a su avance
    const double dxy = std::hypot(m.to[0] - m.from[0], m.to[1] - m.from[1]);
    const double dz = std::fabs(m.to[2] - m.from[2]);
    const double minutes = m.rapid || m.feed <= 0 ? std::max(dxy / rapidXY_, dz / rapidZ_) : std::hypot(dxy, dz) / m.feed;
    playMs_ = minutes * 60000.0 / factor;
    if (playMs_ < 1)
        return true;
    play_ = m;
    moving_ = true;
    abort_ = false;
    playClock_.start();
    emit stateChanged();
    QEventLoop loop;
    QTimer tick;
    tick.setInterval(16);
    QObject::connect(&tick, &QTimer::timeout, &loop, [&] {
        if (abort_ || playClock_.nsecsElapsed() / 1e6 >= playMs_)
            loop.quit();
        else
            emit positionChanged();
    });
    tick.start();
    loop.exec();
    bool done = true;
    if (abort_) {
        // Se queda donde estaba al detenerse
        double x, y, z;
        machinePosition(x, y, z);
        cnc_.setMachinePosition(x, y, z);
        done = false;
    }
    lastMotionMs_ = playClock_.nsecsElapsed() / 1e6;
    moving_ = false;
    abort_ = false;
    emit stateChanged();
    return done;
}

bool SimulatedMachineLink::sendSync(const QString &line, QString *reply, int timeoutMs)
{
    Q_UNUSED(timeoutMs);
    if (moving_) {
        // Una orden mientras otra se mueve (otro botón pulsado durante una medición)
        if (reply)
            *reply = QStringLiteral("error: la máquina simulada aún se está moviendo");
        return false;
    }
    bool ok = true;
    QString text = QString::fromStdString(cnc_.execute(line.toStdString(), ok));
    if (!playMotion()) {
        ok = false;
        text = QStringLiteral("error: movimiento detenido");
    }
    if (reply)
        *reply = text;
    emit response(line, text, ok);
    emit positionChanged();
    return ok;
}

QVector3D SimulatedMachineLink::workOffset() const
{
    return QVector3D(static_cast<float>(cnc_.wcoX()), static_cast<float>(cnc_.wcoY()), static_cast<float>(cnc_.wcoZ()));
}

double SimulatedMachineLink::surfaceWorkZ() const
{
    return cnc_.contactMachineZ() - cnc_.wcoZ();
}

void SimulatedMachineLink::simulateToolChange(double lengthDelta)
{
    toolExtra_ += lengthDelta;
    cnc_.setTool(cnc_.probeKind(), cnc_.ballRadius(), toolExtra_);
    emit positionChanged();
}

void SimulatedMachineLink::mountProbe(const machine::ProbeConfig &probe)
{
    if (probe.type == machine::ProbeType::Mechanical3D) {
        // La sonda 3D es más larga que la fresa: lo indicado en el perfil y un
        // error de 0,37 mm (en la máquina real nunca coincide exacto)
        cnc_.setTool(sim::VirtualProbe::Ball3D, std::max(0.1, probe.tipDiameter / 2), toolExtra_ + probe.zOffset + 0.37);
    } else {
        cnc_.setTool(sim::VirtualProbe::Continuity, 0, toolExtra_);
        cnc_.setContactPlate(probe.plateThickness);
    }
    emit positionChanged();
}

void SimulatedMachineLink::mountTool()
{
    cnc_.setTool(sim::VirtualProbe::Tool, 0, toolExtra_);
    emit positionChanged();
}

void SimulatedMachineLink::setWorld(const sim::VirtualWorld &w)
{
    cnc_.setWorld(w);
    emit positionChanged();
}

void SimulatedMachineLink::send(const QString &line)
{
    if (moving_ && line.trimmed() == QLatin1String("?")) {
        // Estado durante un movimiento: la posición intermedia
        double x, y, z;
        machinePosition(x, y, z);
        auto f = [](double v) { return QString::number(v, 'f', 3); };
        emit response(line,
                      QStringLiteral("<Run|MPos:%1,%2,%3|WCO:%4,%5,%6>")
                          .arg(f(x), f(y), f(z), f(cnc_.wcoX()), f(cnc_.wcoY()), f(cnc_.wcoZ())),
                      true);
        return;
    }
    bool ok = true;
    const std::string reply = cnc_.execute(line.toStdString(), ok);
    emit response(line, QString::fromStdString(reply), ok);
    emit positionChanged();
}

bool MachineLink::sendSync(const QString &line, QString *reply, int timeoutMs)
{
    Q_UNUSED(timeoutMs);
    // Implementación para enlaces que responden dentro de send() (la máquina simulada)
    bool got = false, okResult = false;
    QString text;
    const auto conn = QObject::connect(this, &MachineLink::response, [&](const QString &, const QString &r, bool ok) {
        if (got)
            return;
        got = true;
        okResult = ok;
        text = r;
    });
    send(line);
    QObject::disconnect(conn);
    if (!got)
        text = QStringLiteral("sin respuesta de la máquina");
    if (reply)
        *reply = text;
    return got && okResult;
}

calib::GrblReply LinkGrblIO::send(const std::string &line)
{
    calib::GrblReply r;
    QString text;
    r.ok = link_->sendSync(QString::fromStdString(line), &text);
    r.text = text.toStdString();
    if (!r.ok && text.isEmpty())
        r.text = "sin respuesta de la máquina";
    double x, y, z;
    bool contact;
    if (calib::parsePrb(r.text, x, y, z, contact)) {
        const QVector3D w = link_->workOffset();
        r.probed = true;
        r.contact = contact;
        r.x = x - w.x(), r.y = y - w.y(), r.z = z - w.z();
    }
    return r;
}

} // namespace adza::app
