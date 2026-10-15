// SPDX-License-Identifier: MIT
#include "JogController.h"

#include "MachineLink.h"
#include "grbl/GrblProtocol.h"
#include "machine/GrblCommands.h"

#include <cmath>

namespace adza::app {

namespace {
constexpr int kTickMs = 40;
constexpr int kQueued = 3;          // pasos en cola con GRBL
constexpr double kStepSeconds = 0.1;
const char *kNames[] = {"X+", "X−", "Y+", "Y−", "Z+", "Z−"};
const char *kSettingKeys[] = {"xMas", "xMenos", "yMas", "yMenos", "zMas", "zMenos"};
} // namespace

QString JogKeys::axisName(int a)
{
    return a >= 0 && a < Count ? QString::fromUtf8(kNames[a]) : QString();
}

QVector3D JogKeys::direction(int a)
{
    switch (a) {
    case XPlus: return {1, 0, 0};
    case XMinus: return {-1, 0, 0};
    case YPlus: return {0, 1, 0};
    case YMinus: return {0, -1, 0};
    case ZPlus: return {0, 0, 1};
    case ZMinus: return {0, 0, -1};
    default: return {};
    }
}

int JogKeys::axisOf(int key) const
{
    for (int a = 0; a < Count; ++a)
        if (keys[a] == key && key != 0)
            return a;
    return -1;
}

JogKeys JogKeys::load()
{
    JogKeys k;
    QSettings s;
    s.beginGroup(QStringLiteral("teclado"));
    for (int a = 0; a < Count; ++a)
        k.keys[a] = s.value(QString::fromLatin1(kSettingKeys[a]), k.keys[a]).toInt();
    k.feedXY = s.value(QStringLiteral("avanceXY"), k.feedXY).toDouble();
    k.feedZ = s.value(QStringLiteral("avanceZ"), k.feedZ).toDouble();
    k.shiftSlow = s.value(QStringLiteral("mayusLento"), k.shiftSlow).toBool();
    s.endGroup();
    return k;
}

void JogKeys::save() const
{
    QSettings s;
    s.beginGroup(QStringLiteral("teclado"));
    for (int a = 0; a < Count; ++a)
        s.setValue(QString::fromLatin1(kSettingKeys[a]), keys[a]);
    s.setValue(QStringLiteral("avanceXY"), feedXY);
    s.setValue(QStringLiteral("avanceZ"), feedZ);
    s.setValue(QStringLiteral("mayusLento"), shiftSlow);
    s.endGroup();
}

JogController::JogController(QObject *parent) : QObject(parent)
{
    timer_.setInterval(kTickMs);
    connect(&timer_, &QTimer::timeout, this, &JogController::tick);
}

void JogController::setLink(MachineLink *link)
{
    if (link == link_)
        return;
    stop();
    if (link_)
        disconnect(link_, nullptr, this, nullptr);
    link_ = link;
    if (!link_)
        return;
    connect(link_, &MachineLink::response, this, [this](const QString &line, const QString &reply, bool ok) {
        if (!line.startsWith(QLatin1String("$J=")))
            return;
        // error:15 (fuera del recorrido) u otro: se para y se avisa. Tras «soltar»
        // GRBL puede rechazar los pasos que quedaban: no es un fallo.
        if (!ok && active_) {
            stop();
            emit interrupted(reply);
        }
    });
    connect(link_, &MachineLink::stateChanged, this, [this] {
        if (active_ && (!link_->isConnected() || link_->inAlarm())) {
            stop();
            emit interrupted(QStringLiteral("la máquina se desconectó o entró en alarma"));
        }
    });
}

QString JogController::stepCommand(double seconds) const
{
    // Velocidad de la combinación de ejes: XY con su avance, Z con el suyo
    const bool z = std::fabs(dir_.z()) > 0.5, xy = std::fabs(dir_.x()) + std::fabs(dir_.y()) > 0.5;
    const double feed = xy && z ? std::min(feedXY_, feedZ_) : z ? feedZ_ : feedXY_;
    const double len = feed / 60.0 * seconds;
    const QVector3D d = dir_.normalized() * static_cast<float>(len);
    return QString::fromStdString(machine::grbl::jog(d.x(), d.y(), d.z(), feed));
}

void JogController::move(const QVector3D &dir, double feedXY, double feedZ)
{
    if (dir.isNull()) {
        stop();
        return;
    }
    if (!link_ || !link_->isConnected() || link_->inAlarm())
        return;
    dir_ = dir;
    feedXY_ = std::max(1.0, feedXY);
    feedZ_ = std::max(1.0, feedZ);
    if (!active_) {
        active_ = true;
        sentSeconds_ = 0;
        clock_.start();
        timer_.start();
    }
    tick();
}

void JogController::stop()
{
    if (!active_)
        return;
    active_ = false;
    timer_.stop();
    dir_ = QVector3D();
    if (link_ && !link_->isSimulated() && link_->isConnected())
        link_->realtime(grbl::kJogCancel);   // GRBL frena y descarta los pasos en cola
}

void JogController::tick()
{
    if (!active_ || !link_)
        return;
    if (link_->isSimulated()) {
        // Responde al momento: un paso por tic
        link_->send(stepCommand(kTickMs / 1000.0));
        return;
    }
    // «ok» llega al planificar, no al terminar: se limita por tiempo. Nunca hay más
    // de ~0,3 s de movimiento por delante de lo que la máquina ya ha hecho.
    while (active_ && sentSeconds_ - clock_.elapsed() / 1000.0 < kQueued * kStepSeconds) {
        sentSeconds_ += kStepSeconds;
        link_->send(stepCommand(kStepSeconds));
    }
}

} // namespace adza::app
