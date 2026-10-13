// SPDX-License-Identifier: MIT
#include "ProjectFile.h"

#include "ArchiveReader.h"
#include "ToolLibraryStore.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <miniz.h>

namespace adza::app {

using namespace adza::board;
using board::MachiningSide;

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

QJsonObject placementToJson(const DesignPlacement &p)
{
    return QJsonObject{{"rotationDeg", p.rotationDeg}, {"pivotX", p.pivot.x},     {"pivotY", p.pivot.y},
                       {"pivotSet", p.pivotSet},       {"offsetX", p.offsetX},     {"offsetY", p.offsetY},
                       {"locked", p.locked}};
}

DesignPlacement placementFromJson(const QJsonObject &o)
{
    DesignPlacement p;
    p.rotationDeg = o.value("rotationDeg").toDouble(0);
    p.pivot = geo::Point(o.value("pivotX").toDouble(0), o.value("pivotY").toDouble(0));
    p.pivotSet = o.value("pivotSet").toBool(false);
    p.offsetX = o.value("offsetX").toDouble(0);
    p.offsetY = o.value("offsetY").toDouble(0);
    p.locked = o.value("locked").toBool(false);
    return p;
}

namespace {
const char *opKey(cam::OperationType t)
{
    switch (t) {
    case cam::OperationType::Isolation: return "isolation";
    case cam::OperationType::Clearing: return "clearing";
    case cam::OperationType::Drilling: return "drilling";
    case cam::OperationType::Contour: return "contour";
    case cam::OperationType::LaserExpose: return "laser";
    case cam::OperationType::Pause: return "pause";
    }
    return "isolation";
}
} // namespace

QJsonObject operationToJson(const cam::OperationSpec &s)
{
    return QJsonObject{
        {"id", QString::fromStdString(s.id)},
        {"name", QString::fromStdString(s.name)},
        {"type", opKey(s.type)},
        {"enabled", s.enabled},
        {"side", s.side == MachiningSide::Top ? "top" : "bottom"},
        {"tool", toJson(s.tool)},
        {"hasTool", s.hasTool},
        {"depth", s.depth},
        {"overlap", s.overlap},
        {"passes", s.passes},
        {"clearance", s.clearance},
        {"boundary", s.boundary == cam::ClearBoundary::Stock ? "stock" : "outline"},
        {"drillTolerance", s.drillTolerance},
        {"breakthrough", s.breakthrough},
        {"includePlated", s.includePlated},
        {"includeNonPlated", s.includeNonPlated},
        {"contourSide", s.contourSide == cam::ContourSide::Inside ? "inside" : "outside"},
        {"tabCount", s.tabCount},
        {"tabWidth", s.tabWidth},
        {"tabHeight", s.tabHeight},
        {"laserMode", s.laserMode == cam::LaserMode::Rings ? "rings" : "fill"},
        {"laserRings", s.laserRings},
        {"hatchAngleDeg", s.hatchAngleDeg},
        {"laserInvert", s.laserInvert},
        {"pauseMessage", QString::fromStdString(s.pauseMessage)},
        {"pauseReason", s.pauseReason == cam::PauseReason::ToolChange   ? "toolChange"
                        : s.pauseReason == cam::PauseReason::SideChange ? "sideChange"
                                                                        : "manual"},
        {"automatic", s.automatic},
        {"recalibrateZ", s.recalibrateZ},
    };
}

cam::OperationSpec operationFromJson(const QJsonObject &o, QString *error)
{
    cam::OperationSpec s;
    s.id = o.value("id").toString().toStdString();
    if (s.id.empty())
        s.id = tools::newToolId();
    s.name = o.value("name").toString().toStdString();
    const QString t = o.value("type").toString();
    bool known = false;
    for (auto ty : {cam::OperationType::Isolation, cam::OperationType::Clearing, cam::OperationType::Drilling,
                    cam::OperationType::Contour, cam::OperationType::LaserExpose, cam::OperationType::Pause})
        if (t == QLatin1String(opKey(ty))) {
            s.type = ty;
            known = true;
        }
    if (!known && error)
        *error = QStringLiteral("Tipo de operación desconocido '%1'").arg(t);
    s.enabled = o.value("enabled").toBool(true);
    s.side = o.value("side").toString() == "top" ? MachiningSide::Top : MachiningSide::Bottom;
    s.tool = toolFromJson(o.value("tool").toObject(), error);
    s.hasTool = o.value("hasTool").toBool(true);
    s.depth = o.value("depth").toDouble(s.depth);
    s.overlap = o.value("overlap").toDouble(s.overlap);
    s.passes = o.value("passes").toInt(s.passes);
    s.clearance = o.value("clearance").toDouble(s.clearance);
    s.boundary = o.value("boundary").toString() == "stock" ? cam::ClearBoundary::Stock : cam::ClearBoundary::Outline;
    s.drillTolerance = o.value("drillTolerance").toDouble(s.drillTolerance);
    s.breakthrough = o.value("breakthrough").toDouble(s.breakthrough);
    s.includePlated = o.value("includePlated").toBool(true);
    s.includeNonPlated = o.value("includeNonPlated").toBool(true);
    s.contourSide = o.value("contourSide").toString() == "inside" ? cam::ContourSide::Inside : cam::ContourSide::Outside;
    s.tabCount = o.value("tabCount").toInt(s.tabCount);
    s.tabWidth = o.value("tabWidth").toDouble(s.tabWidth);
    s.tabHeight = o.value("tabHeight").toDouble(s.tabHeight);
    s.laserMode = o.value("laserMode").toString() == "rings" ? cam::LaserMode::Rings : cam::LaserMode::Fill;
    s.laserRings = o.value("laserRings").toInt(s.laserRings);
    s.hatchAngleDeg = o.value("hatchAngleDeg").toDouble(0);
    s.laserInvert = o.value("laserInvert").toBool(false);
    s.pauseMessage = o.value("pauseMessage").toString().toStdString();
    const QString pr = o.value("pauseReason").toString();
    s.pauseReason = pr == "toolChange" ? cam::PauseReason::ToolChange
                    : pr == "sideChange" ? cam::PauseReason::SideChange
                                         : cam::PauseReason::Manual;
    s.automatic = o.value("automatic").toBool(false);
    s.recalibrateZ = o.value("recalibrateZ").toBool(false);
    if (s.isPause())
        s.hasTool = false;
    return s;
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
    QJsonArray ops; // en orden de ejecución
    for (const auto &o : model.operations())
        ops.append(operationToJson(o.spec));
    const QJsonObject root{
        {"format", kFormatTag},
        {"schemaVersion", kSchema},
        {"savedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"machine", machineName},
        {"board", boardToJson(model.board())},
        {"placement", placementToJson(model.placement())},
        {"operations", ops},
        {"sequence", QJsonObject{{"autoPauses", model.sequenceSettings().autoPauses},
                                 {"splitAtPauses", model.sequenceSettings().splitAtPauses}}},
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
    r.placement = placementFromJson(root.value("placement").toObject());
    for (const auto &v : root.value("operations").toArray()) {
        QString e;
        r.operations.append(operationFromJson(v.toObject(), &e));
        if (!e.isEmpty())
            r.messages.append({Severity::Warning, QString(), 0, QStringLiteral("Operación: ") + e});
    }
    r.machineName = root.value("machine").toString();
    {
        const QJsonObject sq = root.value("sequence").toObject();
        r.sequence.autoPauses = sq.value("autoPauses").toBool(true);
        r.sequence.splitAtPauses = sq.value("splitAtPauses").toBool(false);
    }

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
