// SPDX-License-Identifier: MIT
#include "MachineProfileStore.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace adza::app {

using namespace adza::machine;

namespace {
QString probeTypeKey(ProbeType t) { return t == ProbeType::Mechanical3D ? "mechanical3d" : "continuity"; }
ProbeType probeTypeFrom(const QString &s) { return s == "mechanical3d" ? ProbeType::Mechanical3D : ProbeType::Continuity; }
constexpr int kSchema = 1;
} // namespace

QJsonObject toJson(const MachineProfile &p)
{
    QJsonObject o;
    o["schemaVersion"] = kSchema;
    o["name"] = QString::fromStdString(p.name);
    o["model"] = QString::fromStdString(p.model);
    o["controller"] = "grbl-1.1";
    o["firmwareNotes"] = QString::fromStdString(p.firmwareNotes);
    o["travel"] = QJsonObject{{"x", p.travelX}, {"y", p.travelY}, {"z", p.travelZ}};
    o["homingAvailable"] = p.homingAvailable;
    o["maxFeedXY"] = p.maxFeedXY;
    o["maxFeedZ"] = p.maxFeedZ;
    o["spindleMinRpm"] = p.spindleMinRpm;
    o["spindleMaxRpm"] = p.spindleMaxRpm;
    o["baudRate"] = p.baudRate;
    o["safeZ"] = p.safeZ;
    o["accelXY"] = p.accelXY;
    o["accelZ"] = p.accelZ;
    o["junctionDeviation"] = p.junctionDeviation;
    o["toolChangeZ"] = p.toolChangeZ;
    o["spindleSpinup"] = p.spindleSpinup;
    o["laserMaxS"] = p.laserMaxS;
    o["laserSharesSpindleMax"] = p.laserSharesSpindleMax;
    o["laserPointerS"] = p.laserPointerS;
    o["autoLaserMode"] = p.autoLaserMode;
    o["laserOffsetX"] = p.laserOffsetX;
    o["laserOffsetY"] = p.laserOffsetY;
    o["laserOffsetDate"] = QString::fromStdString(p.laserOffsetDate);
    QJsonArray probes;
    for (const auto &s : p.probes) {
        probes.append(QJsonObject{
            {"name", QString::fromStdString(s.name)},
            {"type", probeTypeKey(s.type)},
            {"enabled", s.enabled},
            {"tipDiameter", s.tipDiameter},
            {"plateThickness", s.plateThickness},
            {"zOffset", s.zOffset},
            {"offsetX", s.offsetX},
            {"offsetY", s.offsetY},
            {"offsetDate", QString::fromStdString(s.offsetDate)},
            {"seekFeed", s.seekFeed},
            {"latchFeed", s.latchFeed},
            {"maxTravel", s.maxTravel},
            {"retract", s.retract},
            {"repeatability", s.repeatability},
        });
    }
    o["probes"] = probes;
    o["activeProbe"] = p.activeProbe;
    return o;
}

MachineProfile profileFromJson(const QJsonObject &o, QString *error)
{
    MachineProfile p; // valores por defecto
    auto num = [&](const QJsonObject &obj, const char *key, double def) {
        const auto v = obj.value(QLatin1String(key));
        if (v.isUndefined())
            return def;
        if (!v.isDouble()) {
            if (error && error->isEmpty())
                *error = QStringLiteral("El campo '%1' no es numérico").arg(QLatin1String(key));
            return def;
        }
        return v.toDouble();
    };
    if (o.value("schemaVersion").toInt(kSchema) > kSchema && error)
        *error = QStringLiteral("El perfil se creó con una versión más reciente del programa");
    p.name = o.value("name").toString().toStdString();
    p.model = o.value("model").toString().toStdString();
    p.firmwareNotes = o.value("firmwareNotes").toString().toStdString();
    p.controller = ControllerType::Grbl11;
    const QJsonObject t = o.value("travel").toObject();
    p.travelX = num(t, "x", p.travelX);
    p.travelY = num(t, "y", p.travelY);
    p.travelZ = num(t, "z", p.travelZ);
    p.homingAvailable = o.value("homingAvailable").toBool(p.homingAvailable);
    p.maxFeedXY = num(o, "maxFeedXY", p.maxFeedXY);
    p.maxFeedZ = num(o, "maxFeedZ", p.maxFeedZ);
    p.spindleMinRpm = num(o, "spindleMinRpm", p.spindleMinRpm);
    p.spindleMaxRpm = num(o, "spindleMaxRpm", p.spindleMaxRpm);
    p.baudRate = static_cast<int>(num(o, "baudRate", p.baudRate));
    p.safeZ = num(o, "safeZ", p.safeZ);
    p.accelXY = num(o, "accelXY", p.accelXY);
    p.accelZ = num(o, "accelZ", p.accelZ);
    p.junctionDeviation = num(o, "junctionDeviation", p.junctionDeviation);
    p.toolChangeZ = num(o, "toolChangeZ", p.toolChangeZ);
    p.spindleSpinup = num(o, "spindleSpinup", p.spindleSpinup);
    p.laserMaxS = num(o, "laserMaxS", p.laserMaxS);
    p.laserSharesSpindleMax = o.value("laserSharesSpindleMax").toBool(p.laserSharesSpindleMax);
    p.laserPointerS = num(o, "laserPointerS", p.laserPointerS);
    p.autoLaserMode = o.value("autoLaserMode").toBool(p.autoLaserMode);
    p.laserOffsetX = num(o, "laserOffsetX", 0.0);
    p.laserOffsetY = num(o, "laserOffsetY", 0.0);
    p.laserOffsetDate = o.value("laserOffsetDate").toString().toStdString();
    p.probes.clear();
    for (const auto &v : o.value("probes").toArray()) {
        const QJsonObject s = v.toObject();
        ProbeConfig c;
        c.name = s.value("name").toString().toStdString();
        c.type = probeTypeFrom(s.value("type").toString());
        c.enabled = s.value("enabled").toBool(true);
        c.tipDiameter = num(s, "tipDiameter", c.tipDiameter);
        c.plateThickness = num(s, "plateThickness", c.plateThickness);
        c.zOffset = num(s, "zOffset", c.zOffset);
        c.offsetX = num(s, "offsetX", 0.0);
        c.offsetY = num(s, "offsetY", 0.0);
        c.offsetDate = s.value("offsetDate").toString().toStdString();
        c.seekFeed = num(s, "seekFeed", c.seekFeed);
        c.latchFeed = num(s, "latchFeed", c.latchFeed);
        c.maxTravel = num(s, "maxTravel", c.maxTravel);
        c.retract = num(s, "retract", c.retract);
        c.repeatability = num(s, "repeatability", c.repeatability);
        p.probes.push_back(c);
    }
    p.activeProbe = o.value("activeProbe").toInt(p.probes.empty() ? -1 : 0);
    return p;
}

MachineProfileStore::MachineProfileStore(QString directory)
    : dir_(std::move(directory))
{
    if (dir_.isEmpty())
        dir_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/machines");
    QDir().mkpath(dir_);
}

QString MachineProfileStore::fileNameFor(const QString &name)
{
    QString s = name.trimmed().toLower();
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9áéíóúñü]+")), QStringLiteral("-"));
    s.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    if (s.isEmpty())
        s = QStringLiteral("maquina");
    return s + QStringLiteral(".json");
}

QString MachineProfileStore::pathFor(const QString &name) const
{
    return dir_ + QLatin1Char('/') + fileNameFor(name);
}

QStringList MachineProfileStore::names() const
{
    QStringList out;
    const auto files = QDir(dir_).entryInfoList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    for (const auto &fi : files) {
        QFile f(fi.absoluteFilePath());
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const auto doc = QJsonDocument::fromJson(f.readAll());
        const QString n = doc.object().value("name").toString();
        if (!n.isEmpty())
            out << n;
    }
    out.sort(Qt::CaseInsensitive);
    return out;
}

bool MachineProfileStore::load(const QString &name, MachineProfile &out, QString *error) const
{
    QFile f(pathFor(name));
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = QStringLiteral("No existe el perfil '%1'").arg(name);
        return false;
    }
    QJsonParseError pe{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("Perfil '%1' dañado: %2").arg(name, pe.errorString());
        return false;
    }
    QString e;
    out = profileFromJson(doc.object(), &e);
    if (error)
        *error = e;
    return true;
}

bool MachineProfileStore::save(const MachineProfile &p, QString *error, const QString &previousName)
{
    const QString name = QString::fromStdString(p.name);
    if (name.trimmed().isEmpty()) {
        if (error)
            *error = QStringLiteral("El perfil necesita un nombre");
        return false;
    }
    QSaveFile f(pathFor(name));   // escritura atómica
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(toJson(p)).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    if (!previousName.isEmpty() && fileNameFor(previousName) != fileNameFor(name)) {
        QFile::remove(pathFor(previousName));
        if (activeName() == previousName)
            setActiveName(name);
    }
    return true;
}

bool MachineProfileStore::remove(const QString &name)
{
    const bool ok = QFile::remove(pathFor(name));
    if (ok && activeName() == name)
        setActiveName({});
    return ok;
}

QString MachineProfileStore::activeName() const
{
    QFile f(dir_ + QStringLiteral("/active.txt"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

void MachineProfileStore::setActiveName(const QString &name)
{
    QSaveFile f(dir_ + QStringLiteral("/active.txt"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(name.toUtf8());
        f.commit();
    }
}

bool MachineProfileStore::ensureDefault()
{
    if (!names().isEmpty()) {
        if (activeName().isEmpty() || !names().contains(activeName()))
            setActiveName(names().first());
        return false;
    }
    const auto p = genmitsu3020ProMaxV2();
    save(p);
    setActiveName(QString::fromStdString(p.name));
    return true;
}

} // namespace adza::app
