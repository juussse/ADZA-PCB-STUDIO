// SPDX-License-Identifier: MIT
#include "ToolLibraryStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>

namespace adza::app {

using namespace adza::tools;

namespace {
constexpr int kSchema = 1;

QString typeKey(ToolType t)
{
    switch (t) {
    case ToolType::VBit: return QStringLiteral("vbit");
    case ToolType::EndMill: return QStringLiteral("endmill");
    case ToolType::Drill: return QStringLiteral("drill");
    case ToolType::Laser: return QStringLiteral("laser");
    }
    return QStringLiteral("endmill");
}

bool typeFrom(const QString &s, ToolType &out)
{
    if (s == "vbit") out = ToolType::VBit;
    else if (s == "endmill") out = ToolType::EndMill;
    else if (s == "drill") out = ToolType::Drill;
    else if (s == "laser") out = ToolType::Laser;
    else return false;
    return true;
}
} // namespace

QJsonObject toJson(const Tool &t)
{
    return QJsonObject{
        {"id", QString::fromStdString(t.id)},
        {"name", QString::fromStdString(t.name)},
        {"type", typeKey(t.type)},
        {"diameter", t.diameter},
        {"tipDiameter", t.tipDiameter},
        {"angleDeg", t.angleDeg},
        {"fluteLength", t.fluteLength},
        {"cutDepth", t.cutDepth},
        {"stepDown", t.stepDown},
        {"feedXY", t.feedXY},
        {"feedZ", t.feedZ},
        {"spindleRpm", t.spindleRpm},
        {"laserPower", t.laserPower},
        {"laserPasses", t.laserPasses},
        {"overlap", t.overlap},
        {"notes", QString::fromStdString(t.notes)},
    };
}

Tool toolFromJson(const QJsonObject &o, QString *error)
{
    Tool t;
    auto num = [&](const char *k, double def) {
        const auto v = o.value(QLatin1String(k));
        if (v.isUndefined())
            return def;
        if (!v.isDouble()) {
            if (error && error->isEmpty())
                *error = QStringLiteral("Campo '%1' no numérico").arg(QLatin1String(k));
            return def;
        }
        return v.toDouble();
    };
    t.id = o.value("id").toString().toStdString();
    if (t.id.empty())
        t.id = newToolId();
    t.name = o.value("name").toString().toStdString();
    if (!typeFrom(o.value("type").toString(), t.type) && error && error->isEmpty())
        *error = QStringLiteral("Tipo de herramienta desconocido '%1'").arg(o.value("type").toString());
    t.diameter = num("diameter", t.diameter);
    t.tipDiameter = num("tipDiameter", t.tipDiameter);
    t.angleDeg = num("angleDeg", t.angleDeg);
    t.fluteLength = num("fluteLength", t.fluteLength);
    t.cutDepth = num("cutDepth", t.cutDepth);
    t.stepDown = num("stepDown", t.stepDown);
    t.feedXY = num("feedXY", t.feedXY);
    t.feedZ = num("feedZ", t.feedZ);
    t.spindleRpm = num("spindleRpm", t.spindleRpm);
    t.laserPower = num("laserPower", t.laserPower);
    t.laserPasses = static_cast<int>(num("laserPasses", t.laserPasses));
    t.overlap = num("overlap", t.overlap);
    t.notes = o.value("notes").toString().toStdString();
    return t;
}

ToolLibraryStore::ToolLibraryStore(QString filePath) : path_(std::move(filePath))
{
    if (path_.isEmpty())
        path_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/tools.json");
    QDir().mkpath(QFileInfo(path_).absolutePath());
}

std::vector<Tool> ToolLibraryStore::load(QString *error) const
{
    QFile f(path_);
    if (!f.exists()) {
        auto lib = defaultToolLibrary();
        save(lib);
        return lib;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return defaultToolLibrary();
    }
    QJsonParseError pe{};
    const auto doc = QJsonDocument::fromJson(f.readAll(), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        if (error)
            *error = QStringLiteral("Biblioteca de herramientas dañada (%1): se usa la inicial").arg(pe.errorString());
        return defaultToolLibrary();
    }
    std::vector<Tool> out;
    for (const auto &v : doc.object().value("tools").toArray()) {
        QString e;
        out.push_back(toolFromJson(v.toObject(), &e));
        if (!e.isEmpty() && error && error->isEmpty())
            *error = e;
    }
    return out;
}

bool ToolLibraryStore::save(const std::vector<Tool> &tools, QString *error) const
{
    QJsonArray arr;
    for (const auto &t : tools)
        arr.append(toJson(t));
    QSaveFile f(path_);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(QJsonDocument(QJsonObject{{"schemaVersion", kSchema}, {"tools", arr}}).toJson(QJsonDocument::Indented));
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

} // namespace adza::app
