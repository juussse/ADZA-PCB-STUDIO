// SPDX-License-Identifier: MIT
#include "MachineLink.h"

#include <QRegularExpression>

#include <cmath>

namespace adza::app {

SimulatedMachineLink::SimulatedMachineLink(QObject *parent) : MachineLink(parent) {}

QVector3D SimulatedMachineLink::workPosition() const
{
    return mpos_ - wco_;
}

double SimulatedMachineLink::surfaceWorkZ() const
{
    return surfaceM_ - wco_.z();
}

void SimulatedMachineLink::simulateToolChange(double lengthDelta)
{
    // Una herramienta más larga toca la superficie con el cabezal más alto
    surfaceM_ += lengthDelta;
    mpos_.setZ(std::max<float>(mpos_.z(), static_cast<float>(surfaceM_ + plate_ + 1)));
    emit positionChanged();
}

void SimulatedMachineLink::send(const QString &line)
{
    QString reply;
    const bool ok = handle(line.trimmed().toUpper(), reply);
    emit response(line, reply.isEmpty() ? (ok ? QStringLiteral("ok") : QStringLiteral("error")) : reply, ok);
    emit positionChanged();
}

bool SimulatedMachineLink::handle(const QString &l, QString &reply)
{
    if (alarm_ && !l.startsWith(QLatin1String("$X"))) {
        reply = QStringLiteral("error:9 (máquina en alarma: desbloquee con $X)");
        return false;
    }
    if (l.startsWith(QLatin1String("$X"))) {
        alarm_ = false;
        return true;
    }
    auto val = [&](QChar axis, double &out) {
        const auto m = QRegularExpression(QStringLiteral("%1(-?[0-9.]+)").arg(axis)).match(l);
        if (!m.hasMatch())
            return false;
        out = m.captured(1).toDouble();
        return true;
    };
    const double contact = surfaceM_ + plate_;   // Z de máquina a la que dispara la sonda
    auto moveZ = [&](double target, bool) {
        if (target < surfaceM_ - 1e-9) {
            reply = QStringLiteral("La herramienta chocaría con la placa: movimiento detenido en la superficie");
            mpos_.setZ(static_cast<float>(surfaceM_));
            return false;
        }
        mpos_.setZ(static_cast<float>(target));
        return true;
    };
    double x = 0, y = 0, z = 0;
    if (l.startsWith(QLatin1String("$J="))) {
        const bool rel = l.contains(QLatin1String("G91"));
        const bool hx = val('X', x), hy = val('Y', y), hz = val('Z', z);
        if (rel) {
            mpos_ += QVector3D(hx ? x : 0, hy ? y : 0, 0);
            if (hz)
                return moveZ(mpos_.z() + z, true);
        } else {
            if (hx) mpos_.setX(static_cast<float>(x + wco_.x()));
            if (hy) mpos_.setY(static_cast<float>(y + wco_.y()));
            if (hz)
                return moveZ(z + wco_.z(), true);
        }
        return true;
    }
    if (l.startsWith(QLatin1String("G10 L20 P1"))) {
        if (val('X', x)) wco_.setX(mpos_.x() - static_cast<float>(x));
        if (val('Y', y)) wco_.setY(mpos_.y() - static_cast<float>(y));
        if (val('Z', z)) wco_.setZ(mpos_.z() - static_cast<float>(z));
        return true;
    }
    if (l.contains(QLatin1String("G91")))
        relative_ = true;
    if (l.contains(QLatin1String("G90")))
        relative_ = false;
    if (l.startsWith(QLatin1String("G38.2"))) {
        if (!val('Z', z))
            return false;
        const double target = relative_ ? mpos_.z() + z : z + wco_.z();
        if (mpos_.z() >= contact - 1e-9 && target <= contact + 1e-9) {
            mpos_.setZ(static_cast<float>(contact));
            reply = QStringLiteral("[PRB:%1,%2,%3:1] ok").arg(mpos_.x()).arg(mpos_.y()).arg(contact, 0, 'f', 3);
            return true;
        }
        mpos_.setZ(static_cast<float>(target));
        alarm_ = true;
        reply = QStringLiteral("ALARM:5 (la sonda no tocó nada en el recorrido)");
        return false;
    }
    if (l.startsWith(QLatin1String("G0")) || l.startsWith(QLatin1String("G1"))) {
        if (val('Z', z))
            return moveZ(relative_ ? mpos_.z() + z : z + wco_.z(), l.startsWith(QLatin1String("G1")));
        return true;
    }
    return true;   // G21 y otros modales
}

} // namespace adza::app
