// SPDX-License-Identifier: MIT
#include "ProjectFile.h"

#include "ArchiveReader.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <miniz.h>

namespace adza::app {

using namespace adza::board;

namespace {

constexpr int kSchema = 1;
const char *kFormatTag = "adza-pcb-studio-project";

QString functionKey(layers::LayerFunction f) { return QString::number(static_cast<int>(f)); }

layers::LayerFunction functionFrom(const QJsonValue &v)
{
    const int i = v.toString().toInt();
    for (auto f : layers::allFunctions())
        if (static_cast<int>(f) == i)
            return f;
    return layers::LayerFunction::Unknown;
}

QString safeEntryName(int index, const QString &name)
{
    QString n = name;
    n.replace(QLatin1Char('\\'), QLatin1Char('/'));
    n = n.section(QLatin1Char('/'), -1);
    for (QChar &c : n)
        if (!(c.isLetterOrNumber() || c == '.' || c == '-' || c == '_'))
            c = QLatin1Char('_');
    return QStringLiteral("sources/%1_%2").arg(index, 3, 10, QLatin1Char('0')).arg(n);
}

} // namespace

QJsonObject boardToJson(const BoardSetup &b)
{
    return QJsonObject{
        {"sides", b.sides == Sides::Double ? "double" : "single"},
        {"singleSidedCopper", b.singleSidedCopper == CopperSide::Top ? "top" : "bottom"},
        {"flipAxis", b.flipAxis == FlipAxis::AroundX ? "x" : "y"},
        {"thickness", b.thickness},
        {"copperThickness", b.copperThickness},
        {"stockWidth", b.stockWidth},
        {"stockHeight", b.stockHeight},
        {"stockOriginX", b.stockOrigin.x},
        {"stockOriginY", b.stockOrigin.y},
        {"margin", b.margin},
        {"stockDefined", b.stockDefined},
    };
}

BoardSetup boardFromJson(const QJsonObject &o)
{
    BoardSetup b;
    b.sides = o.value("sides").toString() == "double" ? Sides::Double : Sides::Single;
    b.singleSidedCopper = o.value("singleSidedCopper").toString() == "top" ? CopperSide::Top : CopperSide::Bottom;
    b.flipAxis = o.value("flipAxis").toString() == "x" ? FlipAxis::AroundX : FlipAxis::AroundY;
    b.thickness = o.value("thickness").toDouble(b.thickness);
    b.copperThickness = o.value("copperThickness").toDouble(b.copperThickness);
    b.stockWidth = o.value("stockWidth").toDouble(b.stockWidth);
    b.stockHeight = o.value("stockHeight").toDouble(b.stockHeight);
    b.stockOrigin = geo::Point(o.value("stockOriginX").toDouble(0), o.value("stockOriginY").toDouble(0));
    b.margin = o.value("margin").toDouble(b.margin);
    b.stockDefined = o.value("stockDefined").toBool(false);
    return b;
}

bool saveProject(const QString &path, const ProjectModel &model, const QString &machineName, QString *error)
{
    QJsonArray layers;
    QList<QPair<QString, QByteArray>> entries;
    for (int i = 0; i < model.count(); ++i) {
        const LayerItem &l = model.at(i);
        const QString entry = safeEntryName(i, l.source.name);
        entries.append({entry, l.source.raw});
        layers.append(QJsonObject{
            {"name", l.source.name},
            {"originalPath", l.source.origin},
            {"source", entry},
            {"function", functionKey(l.function)},
            {"functionManual", l.functionAssignedManually},
            {"color", l.color.name(QColor::HexArgb)},
            {"opacity", l.opacity},
            {"visible", l.visible},
        });
    }
    const QJsonObject root{
        {"format", kFormatTag},
        {"schemaVersion", kSchema},
        {"savedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"machine", machineName},
        {"board", boardToJson(model.board())},
        {"layers", layers},
    };
    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Indented);

    // ZIP en memoria y escritura atómica
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
        if (error)
            *error = QStringLiteral("No se pudo crear el ZIP");
        return false;
    }
    bool ok = mz_zip_writer_add_mem(&zip, "project.json", json.constData(), static_cast<size_t>(json.size()),
                                    MZ_DEFAULT_COMPRESSION);
    for (const auto &[name, data] : entries) {
        const QByteArray n = name.toUtf8();
        ok = ok && mz_zip_writer_add_mem(&zip, n.constData(), data.constData(), static_cast<size_t>(data.size()),
                                         MZ_DEFAULT_COMPRESSION);
    }
    void *buf = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
    QByteArray bytes = ok ? QByteArray(static_cast<const char *>(buf), static_cast<qsizetype>(size)) : QByteArray();
    mz_zip_writer_end(&zip);
    if (buf)
        mz_free(buf);
    if (!ok) {
        if (error)
            *error = QStringLiteral("Error al comprimir el proyecto");
        return false;
    }
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(bytes);
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

ProjectLoadResult loadProject(const QString &path)
{
    ProjectLoadResult r;
    QString err;
    const QList<SourceFile> files = readZip(path, err);
    if (files.isEmpty()) {
        r.error = err.isEmpty() ? QStringLiteral("El proyecto está vacío o no es válido") : err;
        return r;
    }
    QHash<QString, QByteArray> byName;
    for (const auto &f : files)
        byName.insert(f.name, f.data);
    if (!byName.contains("project.json")) {
        r.error = QStringLiteral("No es un proyecto de Adza PCB Studio (falta project.json)");
        return r;
    }
    QJsonParseError pe{};
    const auto doc = QJsonDocument::fromJson(byName.value("project.json"), &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        r.error = QStringLiteral("project.json dañado: %1").arg(pe.errorString());
        return r;
    }
    const QJsonObject root = doc.object();
    if (root.value("format").toString() != QLatin1String(kFormatTag)) {
        r.error = QStringLiteral("No es un proyecto de Adza PCB Studio");
        return r;
    }
    if (root.value("schemaVersion").toInt() > kSchema)
        r.messages.append({Severity::Warning, QString(), 0,
                           QStringLiteral("El proyecto se guardó con una versión más reciente; puede faltar información")});
    r.board = boardFromJson(root.value("board").toObject());
    r.machineName = root.value("machine").toString();

    for (const auto &v : root.value("layers").toArray()) {
        const QJsonObject o = v.toObject();
        const QString entry = o.value("source").toString();
        const QString name = o.value("name").toString();
        if (!byName.contains(entry)) {
            r.messages.append({Severity::Error, name, 0, QStringLiteral("Falta el archivo de la capa dentro del proyecto")});
            continue;
        }
        SourceFile sf{name, o.value("originalPath").toString(), byName.value(entry)};
        ImportResult ir = importSources({sf});
        r.messages.append(ir.messages);
        if (ir.layers.isEmpty())
            continue;
        LayerItem it;
        it.source = ir.layers.first();
        it.function = functionFrom(o.value("function"));
        it.functionAssignedManually = o.value("functionManual").toBool();
        it.color = QColor(o.value("color").toString());
        if (!it.color.isValid())
            it.color = defaultColor(it.function);
        it.opacity = o.value("opacity").toDouble(0.75);
        it.visible = o.value("visible").toBool(true);
        r.layers.append(it);
    }
    r.ok = true;
    return r;
}

} // namespace adza::app
