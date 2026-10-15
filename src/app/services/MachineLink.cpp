// SPDX-License-Identifier: MIT
#include "MachineLink.h"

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

QVector3D SimulatedMachineLink::workPosition() const
{
    return QVector3D(static_cast<float>(cnc_.mx() - cnc_.wcoX()), static_cast<float>(cnc_.my() - cnc_.wcoY()),
                     static_cast<float>(cnc_.mz() - cnc_.wcoZ()));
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
