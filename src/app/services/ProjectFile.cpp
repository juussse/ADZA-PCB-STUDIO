// SPDX-License-Identifier: MIT
#include "ProjectFile.h"

#include "ArchiveReader.h"
#include "ToolLibraryStore.h"

#include <cmath>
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
    case cam::OperationType::WorkAreaCut: return "workArea";
    case cam::OperationType::LaserExpose: return "laser";
    case cam::OperationType::Pause: return "pause";
    case cam::OperationType::Fiducials: return "fiducials";
    case cam::OperationType::LaserRefHole: return "laserRefHole";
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
        {"travelZ", s.travelZ},
        {"linkPaths", s.linkPaths},
        {"skipCleared", s.skipCleared},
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
        {"cornerRadius", s.cornerRadius},
        {"laserPurpose", s.laserPurpose == cam::LaserPurpose::SolderMask ? "solderMask" : "etch"},
        {"maskExpansion", s.maskExpansion},
        {"refHoleX", s.refHoleX},
        {"refHoleY", s.refHoleY},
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
                    cam::OperationType::Contour, cam::OperationType::WorkAreaCut, cam::OperationType::LaserExpose, cam::OperationType::Pause, cam::OperationType::Fiducials,
                    cam::OperationType::LaserRefHole})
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
    s.travelZ = o.value("travelZ").toDouble(0.0);
    s.linkPaths = o.value("linkPaths").toBool(true);
    s.skipCleared = o.value("skipCleared").toBool(false);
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
    s.cornerRadius = o.value("cornerRadius").toDouble(0.0);
    s.laserPurpose = o.value("laserPurpose").toString() == "solderMask" ? cam::LaserPurpose::SolderMask
                                                                         : cam::LaserPurpose::EtchResist;
    s.maskExpansion = o.value("maskExpansion").toDouble(0.0);
    s.refHoleX = o.value("refHoleX").toDouble(s.refHoleX);
    s.refHoleY = o.value("refHoleY").toDouble(s.refHoleY);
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


namespace {
QJsonArray pointsToJson(const std::vector<geo::Point> &v)
{
    QJsonArray a;
    for (const auto &p : v)
        a.append(QJsonArray{p.x, p.y});
    return a;
}
std::vector<geo::Point> pointsFromJson(const QJsonValue &v)
{
    std::vector<geo::Point> out;
    for (const auto &e : v.toArray()) {
        const QJsonArray q = e.toArray();
        if (q.size() == 2)
            out.push_back(geo::Point(q[0].toDouble(), q[1].toDouble()));
    }
    return out;
}
QString alignKey(calib::AlignMethod m)
{
    return m == calib::AlignMethod::Fiducials ? "fiducials" : m == calib::AlignMethod::Edges ? "edges" : "none";
}
} // namespace

namespace {
QJsonObject fitToJson(const calib::RigidFit &f)
{
    QJsonArray res;
    for (double v : f.residuals)
        res.append(v);
    return QJsonObject{{"ok", f.ok}, {"angle", f.t.angleRad}, {"tx", f.t.tx}, {"ty", f.t.ty}, {"residuals", res},
                       {"rms", f.rms}, {"max", f.maxResidual}};
}

calib::RigidFit fitFromJson(const QJsonObject &o)
{
    calib::RigidFit f;
    f.ok = o.value("ok").toBool(false);
    f.t.angleRad = o.value("angle").toDouble();
    f.t.tx = o.value("tx").toDouble();
    f.t.ty = o.value("ty").toDouble();
    for (const auto &v : o.value("residuals").toArray())
        f.residuals.push_back(v.toDouble());
    f.rms = o.value("rms").toDouble();
    f.maxResidual = o.value("max").toDouble();
    return f;
}

QJsonArray measurementsToJson(const std::vector<calib::FiducialMeasurement> &v)
{
    QJsonArray a;
    for (const auto &f : v)
        a.append(QJsonObject{{"measured", f.measured}, {"x", f.x}, {"y", f.y}, {"byProbe", f.byProbe}, {"diameter", f.diameter}});
    return a;
}

std::vector<calib::FiducialMeasurement> measurementsFromJson(const QJsonArray &a)
{
    std::vector<calib::FiducialMeasurement> v;
    for (const auto &x : a) {
        const QJsonObject m = x.toObject();
        v.push_back({m.value("measured").toBool(), m.value("x").toDouble(), m.value("y").toDouble(),
                     m.value("byProbe").toBool(), m.value("diameter").toDouble()});
    }
    return v;
}

QJsonObject sectionsToJson(const calib::SectionPlan &p)
{
    QJsonArray secs;
    for (const auto &s : p.sections)
        secs.append(QJsonObject{{"x0", s.x0}, {"y0", s.y0}, {"w", s.w}, {"h", s.h}, {"cut", s.cut},
                                {"fiducials", measurementsToJson(s.fiducials)}, {"fit", fitToJson(s.fit)},
                                {"fitSource", QString::fromStdString(s.fitSource)}, {"wcoX", s.wcoX}, {"wcoY", s.wcoY},
                                {"wcoKnown", s.wcoKnown}});
    QString done;
    for (char c : p.done)
        done.append(c ? QLatin1Char('1') : QLatin1Char('0'));
    return QJsonObject{{"enabled", p.enabled},
                       {"sectionW", p.sectionW},
                       {"sectionH", p.sectionH},
                       {"fiducialDiameter", p.fiducialDiameter},
                       {"fiducialKind", p.fiducialKind == calib::SectionPlan::FiducialKind::LaserMark ? QStringLiteral("laser")
                                                                                                       : QStringLiteral("sonda")},
                       {"overlap", p.overlap},
                       {"fiducials", pointsToJson(p.fiducials)},
                       {"sections", secs},
                       {"done", done},
                       {"programKey", QString::fromStdString(p.programKey)},
                       {"firstEdges", QJsonObject{{"measured", p.firstEdges.measured},
                                                  {"bottom", pointsToJson(p.firstEdges.bottom)},
                                                  {"left", pointsToJson(p.firstEdges.left)}}},
                       {"firstEdgesDate", QString::fromStdString(p.firstEdgesDate)},
                       {"firstBottom", QJsonObject{{"from", p.firstBottom.from}, {"to", p.firstBottom.to}, {"points", p.firstBottom.points}}},
                       {"firstLeft", QJsonObject{{"from", p.firstLeft.from}, {"to", p.firstLeft.to}, {"points", p.firstLeft.points}}},
                       {"firstEdgeSelection", [&] {
                            QJsonArray off;
                            for (int k : p.firstEdgeSelection.off)
                                off.append(k);
                            return QJsonObject{{"a", p.firstEdgeSelection.a}, {"b", p.firstEdgeSelection.b}, {"off", off}};
                        }()},
                       {"fiducialsDrilled", p.fiducialsDrilled},
                       {"fiducialsDrilledNominal", p.fiducialsDrilledNominal},
                       {"wallContact", p.wallContact},
                       {"drillDepth", p.drillDepth},
                       {"programOrder", p.programOrder == calib::SectionPlan::ProgramOrder::ImportOrder ? QStringLiteral("importacion")
                                                                                                       : QStringLiteral("ultimaHerramienta")},
                       {"noMixPrograms", [&] {
                            QJsonArray a;
                            for (const auto &n : p.noMixPrograms)
                                a.append(QString::fromStdString(n));
                            return a;
                        }()},
                       {"lastCut", QJsonObject{{"program", p.lastCutProgram}, {"tool", p.lastCutTool}}},
                       {"strategy", p.strategy == calib::SectionPlan::Strategy::ByOperation ? QStringLiteral("operacion")
                                                                                               : QStringLiteral("seccion")},
                       {"manualOrder", [&] {
                            QJsonArray a;
                            for (const auto &k : p.manualOrder)
                                a.append(QString::fromStdString(k));
                            return a;
                        }()},
                       {"firstWco", QJsonObject{{"x", p.firstWcoX}, {"y", p.firstWcoY}, {"known", p.firstWcoKnown}}},
                       {"lastFit", fitToJson(p.lastFit)},
                       {"lastFitSource", QString::fromStdString(p.lastFitSource)},
                       {"lastWco", QJsonObject{{"x", p.lastWcoX}, {"y", p.lastWcoY}, {"known", p.lastWcoKnown}}},
                       {"lastFitSection", p.lastFitSection},
                       {"lastFiducials", measurementsToJson(p.lastFiducials)},
                       {"lastFitPrevious", QJsonObject{{"fiducials", measurementsToJson(p.lastFitPrevious.fiducials)},
                                                       {"fit", fitToJson(p.lastFitPrevious.fit)},
                                                       {"fitSource", QString::fromStdString(p.lastFitPrevious.fitSource)},
                                                       {"wcoX", p.lastFitPrevious.wcoX},
                                                       {"wcoY", p.lastFitPrevious.wcoY},
                                                       {"wcoKnown", p.lastFitPrevious.wcoKnown}}}};
}

calib::SectionPlan sectionsFromJson(const QJsonObject &o, double boardW, double boardH)
{
    calib::SectionPlan p;
    if (o.isEmpty())
        return p;
    p.enabled = o.value("enabled").toBool(false);
    p.sectionW = o.value("sectionW").toDouble(p.sectionW);
    p.sectionH = o.value("sectionH").toDouble(p.sectionH);
    p.fiducialDiameter = o.value("fiducialDiameter").toDouble(p.fiducialDiameter);
    p.fiducialKind = o.value("fiducialKind").toString() == QLatin1String("laser") ? calib::SectionPlan::FiducialKind::LaserMark
                                                                                  : calib::SectionPlan::FiducialKind::Probe;
    p.overlap = o.value("overlap").toDouble(p.overlap);
    p.fiducials = pointsFromJson(o.value("fiducials"));
    for (const auto &v : o.value("sections").toArray()) {
        const QJsonObject so = v.toObject();
        calib::Section s;
        s.x0 = so.value("x0").toDouble(), s.y0 = so.value("y0").toDouble();
        s.w = so.value("w").toDouble(p.sectionW), s.h = so.value("h").toDouble(p.sectionH);
        s.cut = so.value("cut").toBool(false);
        s.fiducials = measurementsFromJson(so.value("fiducials").toArray());
        s.fit = fitFromJson(so.value("fit").toObject());
        s.fitSource = so.value("fitSource").toString(s.fit.ok ? QStringLiteral("fiduciales") : QString()).toStdString();
        s.wcoX = so.value("wcoX").toDouble(), s.wcoY = so.value("wcoY").toDouble();
        s.wcoKnown = so.value("wcoKnown").toBool(false);
        p.sections.push_back(s);
    }
    for (QChar c : o.value("done").toString())
        p.done.push_back(c == QLatin1Char('1') ? 1 : 0);
    p.programKey = o.value("programKey").toString().toStdString();
    const QJsonObject fe = o.value("firstEdges").toObject();
    if (fe.value("measured").toBool())
        p.firstEdges = calib::solveEdges({}, {}, pointsFromJson(fe.value("bottom")), pointsFromJson(fe.value("left")), boardW,
                                         boardH);
    p.firstEdgesDate = o.value("firstEdgesDate").toString().toStdString();
    auto span = [](const QJsonObject &s, calib::EdgeSettings::Span def) {
        if (s.isEmpty())
            return def;
        return calib::EdgeSettings::Span{s.value("from").toDouble(def.from), s.value("to").toDouble(def.to),
                                         s.value("points").toInt(def.points)};
    };
    p.firstBottom = span(o.value("firstBottom").toObject(), p.firstBottom);
    p.firstLeft = span(o.value("firstLeft").toObject(), p.firstLeft);
    {
        const QJsonObject fs = o.value("firstEdgeSelection").toObject();
        p.firstEdgeSelection.a = fs.value("a").toInt(), p.firstEdgeSelection.b = fs.value("b").toInt();
        for (const auto &v : fs.value("off").toArray())
            p.firstEdgeSelection.off.push_back(v.toInt());
    }
    p.fiducialsDrilled = o.value("fiducialsDrilled").toBool(false);
    p.fiducialsDrilledNominal = o.value("fiducialsDrilledNominal").toBool(false);
    p.wallContact = std::clamp(o.value("wallContact").toDouble(1.2), 0.8, 5.0);
    p.drillDepth = std::max(0.0, o.value("drillDepth").toDouble(0));
    p.programOrder = o.value("programOrder").toString() == QLatin1String("importacion") ? calib::SectionPlan::ProgramOrder::ImportOrder
                                                                                        : calib::SectionPlan::ProgramOrder::ContinueLastTool;
    for (const auto &v : o.value("noMixPrograms").toArray())
        p.noMixPrograms.push_back(v.toString().toStdString());
    p.strategy = o.value("strategy").toString() == QLatin1String("operacion") ? calib::SectionPlan::Strategy::ByOperation
                                                                               : calib::SectionPlan::Strategy::BySection;
    for (const auto &v : o.value("manualOrder").toArray())
        p.manualOrder.push_back(v.toString().toStdString());
    {
        const QJsonObject lc = o.value("lastCut").toObject();
        p.lastCutProgram = lc.value("program").toInt(-1);
        p.lastCutTool = lc.value("tool").toDouble(0);
    }
    {
        const QJsonObject fw = o.value("firstWco").toObject(), lw = o.value("lastWco").toObject();
        p.firstWcoX = fw.value("x").toDouble(), p.firstWcoY = fw.value("y").toDouble(), p.firstWcoKnown = fw.value("known").toBool();
        p.lastFit = fitFromJson(o.value("lastFit").toObject());
        p.lastFitSource = o.value("lastFitSource").toString().toStdString();
        p.lastWcoX = lw.value("x").toDouble(), p.lastWcoY = lw.value("y").toDouble(), p.lastWcoKnown = lw.value("known").toBool();
        p.lastFitSection = o.value("lastFitSection").toInt(-1);
        if (p.lastFitSection >= static_cast<int>(p.sections.size()))
            p.lastFitSection = -1;
        p.lastFiducials = measurementsFromJson(o.value("lastFiducials").toArray());
        const QJsonObject pr = o.value("lastFitPrevious").toObject();
        p.lastFitPrevious.fiducials = measurementsFromJson(pr.value("fiducials").toArray());
        p.lastFitPrevious.fit = fitFromJson(pr.value("fit").toObject());
        p.lastFitPrevious.fitSource = pr.value("fitSource").toString().toStdString();
        p.lastFitPrevious.wcoX = pr.value("wcoX").toDouble(), p.lastFitPrevious.wcoY = pr.value("wcoY").toDouble();
        p.lastFitPrevious.wcoKnown = pr.value("wcoKnown").toBool(false);
    }
    return p;
}
} // namespace

QJsonObject calibrationToJson(const calib::ProjectCalibration &c)
{
    QJsonArray sides;
    for (const auto &sc : c.sides) {
        const auto &h = sc.heightMap;
        QJsonArray z, valid;
        for (double v : h.z)
            z.append(v);
        for (char v : h.valid)
            valid.append(v != 0);
        QJsonArray active;
        for (char v : h.active)
            active.append(v != 0);
        auto selection = [](const calib::PointSelection &s) {
            QJsonArray off;
            for (int k : s.off)
                off.append(k);
            return QJsonObject{{"a", s.a}, {"b", s.b}, {"off", off}};
        };
        QJsonArray fid;
        for (const auto &f : sc.fiducials)
            fid.append(QJsonObject{{"measured", f.measured}, {"x", f.x}, {"y", f.y}, {"byProbe", f.byProbe}, {"diameter", f.diameter}});
        QJsonArray res;
        for (double v : sc.fiducialFit.residuals)
            res.append(v);
        const auto &es = sc.edgeSettings;
        sides.append(QJsonObject{
            {"heightMap", QJsonObject{{"x0", h.x0}, {"y0", h.y0}, {"dx", h.dx}, {"dy", h.dy}, {"nx", h.nx}, {"ny", h.ny},
                                      {"z", z}, {"valid", valid}, {"active", active}, {"extend", h.extend}, {"refX", h.refX},
                                      {"refY", h.refY}, {"incomplete", h.incomplete}, {"simulated", h.simulated}}},
            {"heightSelection", selection(sc.heightSelection)},
            {"edgeSelection", selection(sc.edgeSelection)},
            {"heightMapDate", QString::fromStdString(sc.heightMapDate)},
            {"heightMapProbe", QString::fromStdString(sc.heightMapProbe)},
            {"heightMapRecovered", sc.heightMapRecovered},
            {"heightMapSection", sc.heightMapSection},
            {"heightMapWco", QJsonObject{{"known", sc.heightMapWcoKnown}, {"x", sc.heightMapWcoX}, {"y", sc.heightMapWcoY}}},
            {"fiducials", fid},
            {"fiducialFit", QJsonObject{{"ok", sc.fiducialFit.ok}, {"angle", sc.fiducialFit.t.angleRad},
                                        {"tx", sc.fiducialFit.t.tx}, {"ty", sc.fiducialFit.t.ty}, {"residuals", res},
                                        {"rms", sc.fiducialFit.rms}, {"max", sc.fiducialFit.maxResidual}}},
            {"fiducialDate", QString::fromStdString(sc.fiducialDate)},
            {"edgeSettings", QJsonObject{{"cornerX", es.cornerX}, {"cornerY", es.cornerY}, {"width", es.width},
                                         {"height", es.height}, {"points", es.pointsPerEdge}, {"step", es.step},
                                         {"inset", es.inset}, {"maxSearch", es.maxSearch}, {"clearance", es.clearance},
                                         {"cornerClearance", es.cornerClearance}, {"retreat", es.retreat},
                                         {"maxAngleDeg", es.maxAngleDeg},
                                         {"retract", es.retract}, {"allEdges", es.allEdges}}},
            {"edges", QJsonObject{{"measured", sc.edges.measured}, {"top", pointsToJson(sc.edges.top)},
                                  {"right", pointsToJson(sc.edges.right)}, {"bottom", pointsToJson(sc.edges.bottom)},
                                  {"left", pointsToJson(sc.edges.left)}}},
            {"edgeDate", QString::fromStdString(sc.edgeDate)},
            {"laserEdges", QJsonObject{{"measured", sc.laserEdges.measured}, {"bottom", pointsToJson(sc.laserEdges.bottom)},
                                       {"left", pointsToJson(sc.laserEdges.left)}, {"angle", sc.laserEdges.t.angleRad},
                                       {"tx", sc.laserEdges.t.tx}, {"ty", sc.laserEdges.t.ty},
                                       {"angleDeg", sc.laserEdges.angleDeg}}},
            {"laserEdgeDate", QString::fromStdString(sc.laserEdgeDate)},
        });
    }
    return QJsonObject{
        {"fiducials", QJsonObject{{"kind", c.fiducials.kind == board::FiducialKind::Fine ? "fine" : "wide"},
                                  {"diameter", c.fiducials.diameter},
                                  {"positions", pointsToJson(c.fiducials.positions)}}},
        {"settings", QJsonObject{{"heightMap", c.settings.heightMap}, {"align", alignKey(c.settings.align)},
                                 {"segmentLength", c.settings.segmentLength},
                                 {"shareAlignment", c.settings.shareAlignment}}},
        {"sides", sides},
        {"sections", sectionsToJson(c.sections)},
    };
}

QJsonObject materialToJson(const board::WorkMaterial &m)
{
    return QJsonObject{{"type", board::materialTypeKey(m.type)},
                       {"width", m.width},
                       {"height", m.height},
                       {"thickness", m.thickness}};
}

void applyLegacyTransform(QList<GcodeSource> &gcode, const gcode::JobTransform &common)
{
    // Proyectos de antes de la v0.11.12: una colocación común. Cada programa la recibe igual; el
    // «centro de lo que corta» era el del conjunto: así se colocan exactamente como antes
    gcode::JobTransform t = common;
    if (t.pivot == gcode::JobTransform::Pivot::CutCenter)
        t.pivot = gcode::JobTransform::Pivot::GroupCenter;
    for (auto &g : gcode)
        if (!g.hasOwnTransform)
            g.transform = t;
}

QJsonObject jobTransformToJson(const gcode::JobTransform &t)
{
    return QJsonObject{{"dx", t.dx},
                       {"dy", t.dy},
                       {"rotation", t.rotationDeg},
                       {"scale", t.scale},
                       {"mirrorX", t.mirrorX},
                       {"mirrorY", t.mirrorY},
                       {"pivot", t.pivot == gcode::JobTransform::Pivot::CutCenter     ? "center"
                                 : t.pivot == gcode::JobTransform::Pivot::GroupCenter ? "group"
                                                                                      : "origin"}};
}

gcode::JobTransform jobTransformFromJson(const QJsonObject &o)
{
    gcode::JobTransform t;
    t.dx = o.value("dx").toDouble(0);
    t.dy = o.value("dy").toDouble(0);
    t.rotationDeg = o.value("rotation").toDouble(0);
    t.scale = o.value("scale").toDouble(1);
    if (t.scale <= 0)
        t.scale = 1;
    t.mirrorX = o.value("mirrorX").toBool(false);
    t.mirrorY = o.value("mirrorY").toBool(false);
    // Proyectos de la v0.10.2–0.10.4 (sin el campo): giraban alrededor del centro
    const QString pv = o.value("pivot").toString(QStringLiteral("center"));
    t.pivot = pv == QLatin1String("origin")  ? gcode::JobTransform::Pivot::ProgramOrigin
              : pv == QLatin1String("group") ? gcode::JobTransform::Pivot::GroupCenter
                                             : gcode::JobTransform::Pivot::CutCenter;
    return t;
}

board::WorkMaterial materialFromJson(const QJsonObject &o)
{
    board::WorkMaterial m;
    m.type = board::materialTypeFromKey(o.value("type").toString("wood").toUtf8().constData());
    m.width = o.value("width").toDouble(m.width);
    m.height = o.value("height").toDouble(m.height);
    m.thickness = o.value("thickness").toDouble(m.thickness);
    return m;
}

calib::ProjectCalibration calibrationFromJson(const QJsonObject &o, const board::BoardSetup &b)
{
    calib::ProjectCalibration c;
    c.fiducials.diameter = 3.0;
    if (o.isEmpty()) {
        // Proyecto anterior a la Etapa F: el ancho y el alto de la placa son los del material
        for (auto &sc : c.sides) {
            sc.edgeSettings.width = b.stockWidth;
            sc.edgeSettings.height = b.stockHeight;
        }
        return c;
    }
    const QJsonObject f = o.value("fiducials").toObject();
    c.fiducials.kind = f.value("kind").toString() == "fine" ? board::FiducialKind::Fine : board::FiducialKind::Wide;
    c.fiducials.diameter = f.value("diameter").toDouble(board::defaultFiducialDiameter(c.fiducials.kind));
    c.fiducials.positions = pointsFromJson(f.value("positions"));
    const QJsonObject st = o.value("settings").toObject();
    c.settings.heightMap = st.value("heightMap").toBool(false);
    const QString al = st.value("align").toString();
    c.settings.align = al == "fiducials" ? calib::AlignMethod::Fiducials
                       : al == "edges"   ? calib::AlignMethod::Edges
                                         : calib::AlignMethod::None;
    c.settings.segmentLength = st.value("segmentLength").toDouble(1.0);
    c.settings.shareAlignment = st.value("shareAlignment").toBool(true);
    const QJsonArray sides = o.value("sides").toArray();
    for (int k = 0; k < 2 && k < sides.size(); ++k) {
        const QJsonObject so = sides[k].toObject();
        auto &sc = c.sides[k];
        const QJsonObject h = so.value("heightMap").toObject();
        auto &g = sc.heightMap;
        g.x0 = h.value("x0").toDouble(), g.y0 = h.value("y0").toDouble();
        g.dx = h.value("dx").toDouble(1), g.dy = h.value("dy").toDouble(1);
        g.nx = h.value("nx").toInt(), g.ny = h.value("ny").toInt();
        g.refX = h.value("refX").toDouble(), g.refY = h.value("refY").toDouble();
        bool badZ = false;   // null, texto o NaN guardado: el mapa no se puede usar
        for (const auto &v : h.value("z").toArray()) {
            badZ = badZ || !v.isDouble() || !std::isfinite(v.toDouble());
            g.z.push_back(v.toDouble());
        }
        for (const auto &v : h.value("valid").toArray())
            g.valid.push_back(v.toBool() ? 1 : 0);
        for (const auto &v : h.value("active").toArray())
            g.active.push_back(v.toBool() ? 1 : 0);
        if (g.active.size() != g.z.size())
            g.active.clear();   // proyectos anteriores: todos activos
        g.extend = h.value("extend").toDouble(0.0);
        g.incomplete = h.value("incomplete").toBool(false);
        g.simulated = h.value("simulated").toBool(false);
        // Un mapa con datos rotos se descarta: nunca se corrige la Z con alturas inventadas
        if (!g.measured() || g.valid.size() != g.z.size() || badZ || !(g.dx > 1e-6) || !(g.dy > 1e-6)
            || !std::isfinite(g.x0) || !std::isfinite(g.y0))
            g = calib::HeightGrid{};
        auto selection = [](const QJsonObject &o) {
            calib::PointSelection s;
            s.a = o.value("a").toInt(), s.b = o.value("b").toInt();
            for (const auto &v : o.value("off").toArray())
                s.off.push_back(v.toInt());
            return s;
        };
        sc.heightSelection = selection(so.value("heightSelection").toObject());
        sc.edgeSelection = selection(so.value("edgeSelection").toObject());
        sc.heightMapDate = so.value("heightMapDate").toString().toStdString();
        sc.heightMapProbe = so.value("heightMapProbe").toString().toStdString();
        sc.heightMapRecovered = so.value("heightMapRecovered").toBool(false);
        sc.heightMapSection = so.value("heightMapSection").toInt(-1);
        {
            const QJsonObject w = so.value("heightMapWco").toObject();
            sc.heightMapWcoKnown = w.value("known").toBool(false);
            sc.heightMapWcoX = w.value("x").toDouble(), sc.heightMapWcoY = w.value("y").toDouble();
        }
        if (!g.measured())
            sc.heightMapSection = -1, sc.heightMapWcoKnown = false;
        for (const auto &v : so.value("fiducials").toArray()) {
            const QJsonObject m = v.toObject();
            sc.fiducials.push_back({m.value("measured").toBool(), m.value("x").toDouble(), m.value("y").toDouble(),
                                    m.value("byProbe").toBool(), m.value("diameter").toDouble()});
        }
        const QJsonObject ff = so.value("fiducialFit").toObject();
        sc.fiducialFit.ok = ff.value("ok").toBool(false);
        sc.fiducialFit.t.angleRad = ff.value("angle").toDouble();
        sc.fiducialFit.t.tx = ff.value("tx").toDouble();
        sc.fiducialFit.t.ty = ff.value("ty").toDouble();
        for (const auto &v : ff.value("residuals").toArray())
            sc.fiducialFit.residuals.push_back(v.toDouble());
        sc.fiducialFit.rms = ff.value("rms").toDouble();
        sc.fiducialFit.maxResidual = ff.value("max").toDouble();
        sc.fiducialDate = so.value("fiducialDate").toString().toStdString();
        const QJsonObject es = so.value("edgeSettings").toObject();
        auto &e = sc.edgeSettings;
        e.cornerX = es.value("cornerX").toDouble(0), e.cornerY = es.value("cornerY").toDouble(0);
        e.width = es.value("width").toDouble(b.stockWidth), e.height = es.value("height").toDouble(b.stockHeight);
        e.pointsPerEdge = es.value("points").toInt(3), e.step = es.value("step").toDouble(1.0);
        e.inset = es.value("inset").toDouble(3.0), e.maxSearch = es.value("maxSearch").toDouble(12.0);
        e.clearance = es.value("clearance").toDouble(2.0);
        e.cornerClearance = es.value("cornerClearance").toDouble(15.0);
        e.retreat = es.value("retreat").toDouble(0.0);
        e.maxAngleDeg = es.value("maxAngleDeg").toDouble(1.0);
        e.retract = es.value("retract").toDouble(1.0);
        e.allEdges = es.value("allEdges").toBool(false);
        const QJsonObject eo = so.value("edges").toObject();
        if (eo.value("measured").toBool())
            sc.edges = calib::solveEdges(pointsFromJson(eo.value("top")), pointsFromJson(eo.value("right")),
                                         pointsFromJson(eo.value("bottom")), pointsFromJson(eo.value("left")), e.width,
                                         e.height);
        sc.edgeDate = so.value("edgeDate").toString().toStdString();
        const QJsonObject le = so.value("laserEdges").toObject();
        if (le.value("measured").toBool()) {
            auto &l = sc.laserEdges;
            l.measured = true;
            l.bottom = pointsFromJson(le.value("bottom"));
            l.left = pointsFromJson(le.value("left"));
            l.t.angleRad = le.value("angle").toDouble();
            l.t.tx = le.value("tx").toDouble();
            l.t.ty = le.value("ty").toDouble();
            l.angleDeg = le.value("angleDeg").toDouble(l.t.angleDeg());
        }
        sc.laserEdgeDate = so.value("laserEdgeDate").toString().toStdString();
    }
    c.sections = sectionsFromJson(o.value("sections").toObject(), b.stockWidth, b.stockHeight);
    return c;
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
    // Programas G-code del modo estándar: copia exacta dentro del proyecto
    QJsonArray gcode;
    for (int i = 0; i < model.gcodePrograms().size(); ++i) {
        const auto &g = model.gcodePrograms()[i];
        const QString entry = QStringLiteral("gcode/") + safeEntryName(i, g.name);
        entries.append({entry, g.text});
        gcode.append(QJsonObject{{"name", g.name}, {"originalPath", g.origin}, {"source", entry},
                                 {"transform", jobTransformToJson(g.transform)},
                                 {"group", g.group},
                                 {"kind", g.kind == GcodeSource::Kind::Laser ? QStringLiteral("laser")
                                          : g.kind == GcodeSource::Kind::Mill ? QStringLiteral("fresa")
                                                                              : QStringLiteral("auto")},
                                 {"tabs", QJsonObject{{"on", g.tabs}, {"count", g.tabCount}, {"length", g.tabLength}, {"height", g.tabHeight}}},
                                 {"groupTransform", jobTransformToJson(g.groupTransform)}});
    }
    const QJsonObject root{
        {"format", kFormatTag},
        {"schemaVersion", kSchema},
        {"savedAt", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
        {"machine", machineName},
        {"mode", model.isStandardMode() ? "standard" : "pcb"},
        {"material", materialToJson(model.material())},
        {"gcode", gcode},
        {"jobTransform", jobTransformToJson(model.jobTransform())},
        {"board", boardToJson(model.board())},
        {"placement", placementToJson(model.placement())},
        {"operations", ops},
        {"sequence", QJsonObject{{"autoPauses", model.sequenceSettings().autoPauses}}},
        {"calibration", calibrationToJson(model.persistentCalibration())},   // nunca lo de un ensayo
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
    r.mode = root.value("mode").toString() == QLatin1String("standard") ? board::WorkMode::Standard : board::WorkMode::Pcb;
    if (root.contains("material"))
        r.material = materialFromJson(root.value("material").toObject());
    for (const auto &v : root.value("gcode").toArray()) {
        const QJsonObject o = v.toObject();
        const QString entry = o.value("source").toString();
        GcodeSource g;
        g.name = o.value("name").toString();
        g.origin = o.value("originalPath").toString();
        if (!byName.contains(entry)) {
            r.messages.append({Severity::Error, g.name, 0, QStringLiteral("Falta el programa G-code dentro del proyecto")});
            continue;
        }
        g.text = byName.value(entry);
        g.hasOwnTransform = o.contains("transform");
        if (g.hasOwnTransform)
            g.transform = jobTransformFromJson(o.value("transform").toObject());
        g.group = o.value("group").toString();
        {
            const QString k = o.value("kind").toString();
            g.kind = k == QLatin1String("laser") ? GcodeSource::Kind::Laser
                     : k == QLatin1String("fresa") ? GcodeSource::Kind::Mill
                                                   : GcodeSource::Kind::Auto;
        }
        {
            const QJsonObject t = o.value("tabs").toObject();
            g.tabs = t.value("on").toBool(false);
            g.tabCount = std::clamp(t.value("count").toInt(4), 1, 50);
            g.tabLength = std::clamp(t.value("length").toDouble(5.0), 0.5, 100.0);
            g.tabHeight = std::clamp(t.value("height").toDouble(1.5), 0.1, 50.0);
        }
        if (!g.group.isEmpty())
            g.groupTransform = jobTransformFromJson(o.value("groupTransform").toObject());
        r.gcode.append(g);
    }
    r.jobTransform = jobTransformFromJson(root.value("jobTransform").toObject());
    applyLegacyTransform(r.gcode, r.jobTransform);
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
    }
    r.calibration = calibrationFromJson(root.value("calibration").toObject(), r.board);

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
