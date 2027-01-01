// SPDX-License-Identifier: MIT
#include "HeightMapHistory.h"

#include <cmath>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <algorithm>

namespace adza::app {

namespace {
QString &overrideDir()
{
    static QString d;
    return d;
}

QByteArray fingerprint(const calib::HeightGrid &g, board::MachiningSide side)
{
    QByteArray b;
    b += side == board::MachiningSide::Top ? "T" : "B";
    for (double v : {g.x0, g.y0, g.dx, g.dy, g.refX, g.refY, double(g.nx), double(g.ny)})
        b += QByteArray::number(v, 'f', 4) + ';';
    for (double v : g.z)
        b += QByteArray::number(v, 'f', 4) + ';';
    return QCryptographicHash::hash(b, QCryptographicHash::Sha1).toHex().left(10);
}

QJsonObject toJson(const HeightMapRecord &r)
{
    QJsonArray z, valid;
    for (double v : r.grid.z)
        z.append(v);
    for (char v : r.grid.valid)
        valid.append(v != 0);
    QJsonArray active;
    for (char v : r.grid.active)
        active.append(v != 0);
    const auto &g = r.grid;
    return QJsonObject{
        {"formato", "adza-mapa-alturas-1"},
        {"when", r.when.toString(Qt::ISODate)},
        {"project", r.project},
        {"side", r.side == board::MachiningSide::Top ? "top" : "bottom"},
        {"probe", r.probe},
        {"grid", QJsonObject{{"x0", g.x0}, {"y0", g.y0}, {"dx", g.dx}, {"dy", g.dy}, {"nx", g.nx}, {"ny", g.ny},
                             {"refX", g.refX}, {"refY", g.refY}, {"z", z}, {"valid", valid}, {"active", active},
                             {"extend", g.extend}, {"simulated", g.simulated}}},
    };
}

bool fromJson(const QJsonObject &o, HeightMapRecord &r)
{
    r.when = QDateTime::fromString(o.value("when").toString(), Qt::ISODate);
    r.project = o.value("project").toString();
    r.side = o.value("side").toString() == "bottom" ? board::MachiningSide::Bottom : board::MachiningSide::Top;
    r.probe = o.value("probe").toString();
    const QJsonObject g = o.value("grid").toObject();
    auto &h = r.grid;
    h.x0 = g.value("x0").toDouble(), h.y0 = g.value("y0").toDouble();
    h.dx = g.value("dx").toDouble(1), h.dy = g.value("dy").toDouble(1);
    h.nx = g.value("nx").toInt(), h.ny = g.value("ny").toInt();
    h.refX = g.value("refX").toDouble(), h.refY = g.value("refY").toDouble();
    bool badZ = false;
    for (const auto &v : g.value("z").toArray()) {
        badZ = badZ || !v.isDouble() || !std::isfinite(v.toDouble());
        h.z.push_back(v.toDouble());
    }
    for (const auto &v : g.value("valid").toArray())
        h.valid.push_back(v.toBool() ? 1 : 0);
    if (h.valid.size() != h.z.size())
        h.valid.assign(h.z.size(), 1);
    for (const auto &v : g.value("active").toArray())
        h.active.push_back(v.toBool() ? 1 : 0);
    if (h.active.size() != h.z.size())
        h.active.clear();
    h.extend = g.value("extend").toDouble(0.0);
    h.simulated = g.value("simulated").toBool(false);   // recuperado sigue siendo simulado: nunca para la máquina real
    // Datos rotos (alturas no numéricas, separación nula): no se ofrece recuperarlo
    return h.measured() && !badZ && h.dx > 1e-6 && h.dy > 1e-6 && h.usable(nullptr, true);
}
} // namespace

QString HeightMapRecord::label() const
{
    return QStringLiteral("%1 · cara %2 · %3 × %4 puntos · %5%6")
        .arg(when.toString(QStringLiteral("dd/MM HH:mm")),
             side == board::MachiningSide::Top ? QStringLiteral("superior") : QStringLiteral("inferior"))
        .arg(grid.nx)
        .arg(grid.ny)
        .arg(project.isEmpty() ? QStringLiteral("sin guardar") : project,
             grid.simulated ? QStringLiteral(" · máquina simulada") : QString());
}

QString HeightMapHistory::directory()
{
    if (!overrideDir().isEmpty())
        return overrideDir();
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/mapas_altura");
}

void HeightMapHistory::setDirectory(const QString &dir)
{
    overrideDir() = dir;
}

HeightMapRecord HeightMapHistory::save(const calib::HeightGrid &grid, board::MachiningSide side, const QString &project,
                                       const QString &probe, const QDateTime &when)
{
    HeightMapRecord r;
    if (!grid.usable(nullptr, true))   // nunca un mapa a medias o con datos rotos (los simulados, marcados)
        return r;
    QDir dir(directory());
    if (!dir.mkpath(QStringLiteral(".")))
        return r;
    const QString fp = QString::fromLatin1(fingerprint(grid, side));
    // El mismo mapa ya guardado: no se repite
    for (const auto &e : dir.entryList({QStringLiteral("*_%1.json").arg(fp)}, QDir::Files)) {
        HeightMapRecord old;
        if (load(e.chopped(5), old))
            return old;
    }
    r.when = when;
    r.project = project;
    r.side = side;
    r.probe = probe;
    r.grid = grid;
    r.id = when.toString(QStringLiteral("yyyyMMdd-HHmmss")) + QLatin1Char('_') + fp;
    QFile f(dir.filePath(r.id + QStringLiteral(".json")));
    if (!f.open(QIODevice::WriteOnly)) {
        r.id.clear();
        return r;
    }
    f.write(QJsonDocument(toJson(r)).toJson(QJsonDocument::Indented));
    f.close();
    // Solo los más recientes
    QStringList all = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    while (all.size() > kMaxRecords)
        dir.remove(all.takeFirst());
    return r;
}

QList<HeightMapRecord> HeightMapHistory::list()
{
    QList<HeightMapRecord> out;
    QDir dir(directory());
    QStringList files = dir.entryList({QStringLiteral("*.json")}, QDir::Files, QDir::Name);
    std::reverse(files.begin(), files.end());   // el nombre empieza por la fecha
    for (const auto &e : files) {
        HeightMapRecord r;
        if (load(e.chopped(5), r))
            out << r;
    }
    return out;
}

bool HeightMapHistory::load(const QString &id, HeightMapRecord &out)
{
    QFile f(QDir(directory()).filePath(id + QStringLiteral(".json")));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const QJsonDocument d = QJsonDocument::fromJson(f.readAll());
    if (!d.isObject())
        return false;
    out = HeightMapRecord{};
    out.id = id;
    return fromJson(d.object(), out);
}

} // namespace adza::app
