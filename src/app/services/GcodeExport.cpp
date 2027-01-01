// SPDX-License-Identifier: MIT
#include "GcodeExport.h"

#include <QHash>

#include "gcode/Tabs.h"

#include "calib/DoubleSide.h"

#include "calib/GcodeCorrector.h"
#include "gcode/GcodeProgram.h"
#include "gcode/StandardJob.h"
#include "gcode/Transform.h"

#include <algorithm>
#include <climits>

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>

#include "gcode/GcodeProgram.h"

#include <miniz.h>

namespace adza::app {

gcode::MotionLimits motionLimits(const machine::MachineProfile &m)
{
    gcode::MotionLimits l;
    l.maxRateXY = m.maxFeedXY;
    l.maxRateZ = m.maxFeedZ;
    l.accelXY = m.accelXY;
    l.accelZ = m.accelZ;
    l.junctionDeviation = m.junctionDeviation;
    return l;
}

SectionsView sectionsView(const ProjectModel &model, const StandardJob &job, const machine::MachineProfile &machine,
                          int selectedSection, bool ignoreDone)
{
    SectionsView v;
    const auto &plan = model.sectionPlan();
    std::vector<std::string> texts;
    for (size_t i = 0; i < job.programs.size(); ++i) {
        const auto &prog = job.programs[i];
        v.programFirstId.push_back(static_cast<int>(v.trajectories.size()));
        v.programs.push_back(prog.get());
        if (!prog)
            continue;
        std::vector<calib::ToolAt> tools;
        if (i < job.job.files.size()) {
            const auto &f = job.job.files[i];
            texts.push_back(prog->laser ? f.text + "\n(laser)" : f.text);   // (el tipo cambia los trozos)
            if (f.hasTool)
                tools.push_back({1, f.tool.diameter});
            for (const auto &t : f.toolsByLine)
                tools.push_back({t.first, t.second.diameter});
        }
        const auto t = calib::splitTrajectories(*prog, static_cast<int>(i), static_cast<int>(v.trajectories.size()), tools);
        v.trajectories.insert(v.trajectories.end(), t.begin(), t.end());
    }
    v.programKey = calib::sectionsKey(calib::programsKey(texts), plan);
    // Los trozos dependen de los programas, las secciones y los fiduciales: lo hecho solo vale
    // si no cambiaron
    v.assignment = calib::assignSections(plan, v.trajectories, v.programs);
    v.doneValid = plan.done.empty() || (plan.programKey == v.programKey && plan.done.size() == v.assignment.pieces.size());
    if (ignoreDone && v.doneValid && !plan.done.empty()) {
        // Volver a cortar lo ya hecho: el reparto como si no hubiera nada hecho
        calib::SectionPlan effective = plan;
        effective.done.clear();
        v.assignment = calib::assignSections(effective, v.trajectories, v.programs);
    } else if (!v.doneValid) {
        calib::SectionPlan effective = plan;
        effective.done.clear();
        v.assignment = calib::assignSections(effective, v.trajectories, v.programs);
        v.planDiagnostics.push_back({Severity::Warning, 0,
                                     "Los programas, las secciones o los fiduciales cambiaron desde que se cortó la primera "
                                     "sección: no se sabe qué trozos están hechos (se consideran todos por hacer)"});
    }
    const auto d = calib::checkSectionPlan(plan, model.material().width, model.material().height, machine.travelX,
                                           machine.travelY);
    v.planDiagnostics.insert(v.planDiagnostics.end(), d.begin(), d.end());
    if (!v.assignment.unplaceable.empty())
        v.planDiagnostics.push_back({Severity::Warning, 0,
                                     std::to_string(v.assignment.unplaceable.size())
                                         + " trozo(s) quedan fuera de todas las secciones (en violeta): mueva o añada "
                                           "secciones"});
    // Estado de cada movimiento (para el visor)
    for (size_t i = 0; i < job.programs.size(); ++i) {
        const auto &prog = job.programs[i];
        v.moveState.emplace_back(prog ? prog->moves.size() : 0, 0);
        // (sin trozo = 0; se marca abajo)
    }
    auto rank = [](char st) {   // lo que más importa ver
        switch (st) {
        case 2: return 5;
        case 3: return 4;
        case 4: return 3;
        case 0: return 2;
        default: return 1;
        }
    };
    std::vector<std::vector<char>> seen(v.moveState.size());
    for (size_t i = 0; i < v.moveState.size(); ++i)
        seen[i].assign(v.moveState[i].size(), 0);
    const auto &done = v.doneValid ? plan.done : std::vector<char>{};
    for (const auto &pc : v.assignment.pieces) {
        const size_t id = static_cast<size_t>(pc.id);
        char st = 0;
        if (id < done.size() && done[id])
            st = 1;
        else if (pc.section < 0)
            st = 2;
        else if (pc.hazard)
            st = 4;
        else if (pc.section == selectedSection)
            st = 3;
        if (pc.program < 0 || pc.program >= static_cast<int>(v.moveState.size()))
            continue;
        auto &ms = v.moveState[static_cast<size_t>(pc.program)];
        auto &sn = seen[static_cast<size_t>(pc.program)];
        for (size_t k = pc.firstMove; k <= pc.lastMove && k < ms.size(); ++k)
            if (!sn[k] || rank(st) > rank(ms[k]))
                ms[k] = st, sn[k] = 1;
    }
    return v;
}

std::vector<int> sectionTrajectoryIds(const SectionsView &v, int k)
{
    std::vector<int> ids, last;
    for (size_t i = 0; i < v.assignment.owner.size(); ++i)
        if (v.assignment.owner[i] == k)
            (v.assignment.pieces[i].hazard ? last : ids).push_back(static_cast<int>(i));
    ids.insert(ids.end(), last.begin(), last.end());
    return ids;
}

StandardJob buildStandardJob(const ProjectModel &model, const machine::MachineProfile &machine)
{
    StandardJob s;
    for (const auto &d : board::validate(model.material(), &machine))
        if (d.severity == Severity::Error)
            s.job.diagnostics.push_back({Severity::Error, 0, "Material: " + d.message});
    const auto &files = model.gcodePrograms();
    if (files.isEmpty()) {
        s.job.diagnostics.push_back(
            {Severity::Error, 0, "No hay ningún programa G-code: ábralo en Preparar → Programa G-code"});
        return s;
    }
    const auto lim = motionLimits(machine);
    const int n = static_cast<int>(files.size());
    std::vector<gcode::ToolChangeRewrite> rewrites;
    std::vector<std::vector<geo::Point>> tabPoints(static_cast<size_t>(n));
    std::vector<Diagnostics> tabDiags(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const auto &src = files[i];
        rewrites.push_back(gcode::rewriteToolChanges(src.text.toStdString()));
        // Lengüetas en los contornos que atraviesan (en las coordenadas del programa; se colocan con él)
        if (src.tabs) {
            gcode::TabOptions to;
            to.count = src.tabCount, to.length = src.tabLength, to.height = src.tabHeight;
            to.thickness = model.material().thickness;
            to.toolDiameter = gcode::programTools(rewrites.back().text).byLine.front().second.diameter;
            auto tr = gcode::addTabs(rewrites.back().text, to);
            rewrites.back().text = std::move(tr.text);
            tabPoints[static_cast<size_t>(i)] = std::move(tr.tabs);
            tabDiags[static_cast<size_t>(i)] = std::move(tr.diagnostics);
        }
    }
    // Colocación de cada programa: se gira, espeja y escala alrededor de su X0 Y0, del centro de
    // lo que corta o del centro de lo que cortan todos juntos
    std::vector<geo::BBox> boxes(static_cast<size_t>(n));
    geo::BBox group;
    bool needBoxes = false;
    for (const auto &src : files)
        needBoxes = needBoxes || (!src.transform.identity() && src.transform.pivot != gcode::JobTransform::Pivot::ProgramOrigin);
    if (needBoxes)
        for (int i = 0; i < n; ++i) {
            double a, b, c, d;
            if (gcode::feedBounds(gcode::parseProgram(rewrites[static_cast<size_t>(i)].text, {}), a, b, c, d)) {
                boxes[static_cast<size_t>(i)].extend(geo::Point(a, b));
                boxes[static_cast<size_t>(i)].extend(geo::Point(c, d));
                group.extend(geo::Point(a, b));
                group.extend(geo::Point(c, d));
            }
        }
    std::vector<gcode::Affine2D> affines(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        const gcode::JobTransform &jt = files[i].transform;
        geo::Point pv(0.0, 0.0);
        if (jt.pivot == gcode::JobTransform::Pivot::CutCenter && boxes[static_cast<size_t>(i)].valid)
            pv = geo::Point((boxes[static_cast<size_t>(i)].minX + boxes[static_cast<size_t>(i)].maxX) / 2, (boxes[static_cast<size_t>(i)].minY + boxes[static_cast<size_t>(i)].maxY) / 2);
        else if (jt.pivot == gcode::JobTransform::Pivot::GroupCenter && group.valid)
            pv = geo::Point((group.minX + group.maxX) / 2, (group.minY + group.maxY) / 2);
        s.pivots.push_back(pv);
        if (!jt.identity()) {
            s.transformed = true;
            affines[static_cast<size_t>(i)] = gcode::makeAffine(jt, pv.x, pv.y);
        }
    }
    if (!s.pivots.empty())
        s.pivotX = s.pivots.front().x, s.pivotY = s.pivots.front().y;
    // Grupos de colocación: la del grupo encima de la de cada programa (se mueven como un sólido)
    {
        auto ownBox = [&](int i) {
            geo::BBox b;
            const auto &ob = boxes[static_cast<size_t>(i)];
            if (!ob.valid) {
                double a0, b0, a1, b1;
                if (!gcode::feedBounds(gcode::parseProgram(rewrites[static_cast<size_t>(i)].text, {}), a0, b0, a1, b1))
                    return b;
                const gcode::Affine2D &A = affines[static_cast<size_t>(i)];
                for (double x : {a0, a1})
                    for (double y : {b0, b1}) {
                        double ox, oy;
                        A.apply(x, y, ox, oy);
                        b.extend(geo::Point(ox, oy));
                    }
                return b;
            }
            const gcode::Affine2D &A = affines[static_cast<size_t>(i)];
            for (double x : {ob.minX, ob.maxX})
                for (double y : {ob.minY, ob.maxY}) {
                    double ox, oy;
                    A.apply(x, y, ox, oy);
                    b.extend(geo::Point(ox, oy));
                }
            return b;
        };
        QHash<QString, geo::BBox> groupBoxes;
        for (int i = 0; i < n; ++i)
            if (!files[i].group.isEmpty() && !files[i].groupTransform.identity()
                && files[i].groupTransform.pivot != gcode::JobTransform::Pivot::ProgramOrigin)
                groupBoxes[files[i].group].extend(ownBox(i));
        for (int i = 0; i < n; ++i) {
            const auto &gt = files[i].groupTransform;
            if (files[i].group.isEmpty() || gt.identity())
                continue;
            geo::Point pv(0.0, 0.0);
            const geo::BBox gb = groupBoxes.value(files[i].group);
            if (gt.pivot != gcode::JobTransform::Pivot::ProgramOrigin && gb.valid)
                pv = geo::Point((gb.minX + gb.maxX) / 2, (gb.minY + gb.maxY) / 2);
            const gcode::Affine2D G = gcode::makeAffine(gt, pv.x, pv.y), A = affines[static_cast<size_t>(i)];
            gcode::Affine2D c;   // G ∘ A
            c.a = G.a * A.a + G.b * A.c, c.b = G.a * A.b + G.b * A.d;
            c.c = G.c * A.a + G.d * A.c, c.d = G.c * A.b + G.d * A.d;
            c.e = G.a * A.e + G.b * A.f + G.e, c.f = G.c * A.e + G.d * A.f + G.f;
            affines[static_cast<size_t>(i)] = c;
            s.transformed = true;
        }
    }
    for (int i = 0; i < n; ++i) {
        const auto &src = files[i];
        const std::string name = src.name.toStdString();
        gcode::ToolChangeRewrite &rw = rewrites[static_cast<size_t>(i)];
        Diagnostics d = rw.diagnostics;
        std::vector<int> lineMap;   // vacío: mismas líneas que el original
        if (!src.transform.identity() || (!src.group.isEmpty() && !src.groupTransform.identity())) {
            gcode::TransformResult tr = gcode::transformProgram(rw.text, affines[static_cast<size_t>(i)]);
            rw.text = std::move(tr.text);
            d.insert(d.end(), tr.diagnostics.begin(), tr.diagnostics.end());
            lineMap = std::move(tr.lineMap);
        }
        auto toOriginal = [&lineMap](Diagnostics v) {
            for (auto &x : v)
                if (x.line > 0 && x.line <= static_cast<int>(lineMap.size()))
                    x.line = lineMap[static_cast<size_t>(x.line - 1)];
            return v;
        };
        // Las lengüetas, donde queda el programa colocado
        for (auto &t : tabPoints[static_cast<size_t>(i)]) {
            double x = t.x, y = t.y;
            if (!src.transform.identity() || (!src.group.isEmpty() && !src.groupTransform.identity()))
                affines[static_cast<size_t>(i)].apply(t.x, t.y, x, y);
            t = geo::Point(x, y);
        }
        s.tabs.push_back(tabPoints[static_cast<size_t>(i)]);
        d.insert(d.end(), tabDiags[static_cast<size_t>(i)].begin(), tabDiags[static_cast<size_t>(i)].end());
        auto prog = std::make_shared<gcode::Program>(gcode::parseProgram(rw.text, lim));
        prog->laser = files[i].kind == GcodeSource::Kind::Laser
                      || (files[i].kind == GcodeSource::Kind::Auto && gcode::looksLikeLaser(*prog));
        const Diagnostics pd = toOriginal(prog->diagnostics);
        d.insert(d.end(), pd.begin(), pd.end());
        const Diagnostics st = toOriginal(gcode::checkAgainstStock(*prog, model.material(), &machine));
        d.insert(d.end(), st.begin(), st.end());
        // Por línea; los avisos generales (línea 0) al final
        std::stable_sort(d.begin(), d.end(), [](const Diagnostic &a, const Diagnostic &b) {
            const int la = a.line > 0 ? a.line : INT_MAX, lb = b.line > 0 ? b.line : INT_MAX;
            return la < lb;
        });

        cam::GcodeFile f;
        f.name = name;
        f.title = n > 1 ? "Archivo " + std::to_string(i + 1) + " de " + std::to_string(n) : std::string("Programa G-code");
        f.text = rw.text;
        f.index = i;
        f.count = n;
        f.side = board::MachiningSide::Top;
        f.estimatedSeconds = prog->totalSeconds;
        f.lines = prog->lineCount;
        // Herramientas del programa (cabecera de Fusion y palabras T): la simulación usa su diámetro
        gcode::ProgramTools pt = gcode::programTools(rw.text);
        if (prog->laser) {
            // Láser (también si se enciende con M3): la máquina pasa a modo láser ($32=1) para él
            for (auto &tl : pt.byLine) {
                if (tl.second.type != tools::ToolType::Laser)
                    tl.second.name = "Láser";
                tl.second.type = tools::ToolType::Laser;
            }
        }
        f.toolsByLine = pt.byLine;
        f.tool = pt.byLine.front().second;
        f.hasTool = true;
        f.firstTool = f.tool.name;
        d.insert(d.end(), pt.diagnostics.begin(), pt.diagnostics.end());
        if (i > 0) {
            // Cada archivo suele ser de otra herramienta (Fusion exporta uno por herramienta)
            f.toolChange = true;
            f.recalibrateZ = true;
            f.pauseTitle = "Cambio de archivo";
            f.beforeRunning = "Monte la herramienta de «" + name + "» y vuelva a fijar el cero Z";
        }
        s.job.files.push_back(f);
        for (auto x : d) {
            x.message = "«" + name + "»" + (x.line > 0 ? ", línea " + std::to_string(x.line) : std::string()) + ": " + x.message;
            s.job.diagnostics.push_back(std::move(x));
        }
        s.fileDiagnostics.push_back(std::move(d));
        s.programs.push_back(prog);
        s.toolChanges.push_back(rw.count);
    }
    s.job.pauses = n - 1;
    return s;
}

cam::PostResult buildGcode(const ProjectModel &model, const machine::MachineProfile &machine, const QString &programName)
{
    if (model.isStandardMode())
        return buildStandardJob(model, machine).job;
    std::vector<cam::PostStep> steps;
    for (int i = 0; i < model.operationCount(); ++i) {
        const auto &op = model.operation(i);
        cam::PostStep st;
        st.spec = &op.spec;
        st.stepNumber = i + 1;
        if (!op.spec.isPause() && op.status == OpStatus::Ready && op.result)
            st.result = op.result.get();
        steps.push_back(st);
    }
    cam::PostOptions o;
    o.programName = programName.isEmpty() ? std::string("programa") : programName.toStdString();
    o.generatedAt = QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH:mm")).toStdString();
    o.appVersion = QCoreApplication::applicationVersion().toStdString();
    cam::PostResult r = cam::postProcessGrbl(steps, model.board(), machine, o);
    if (model.operationCount() == 0)
        r.diagnostics.push_back({Severity::Error, 0, "La secuencia está vacía: añada operaciones en la pestaña Operaciones"});
    return r;
}

std::vector<calib::JobArea> jobAreas(const cam::PostResult &r)
{
    std::vector<calib::JobArea> out;
    for (const auto &f : r.files) {
        calib::JobArea a;
        a.side = f.side;
        const gcode::Program p = gcode::parseProgram(f.text, {});
        for (const auto &m : p.moves) {
            if (!m.cutting())
                continue;
            if (a.cutPoints.empty() || a.cutPoints.back().x != m.from.x || a.cutPoints.back().y != m.from.y)
                a.cutPoints.push_back({m.from.x, m.from.y});
            a.cutPoints.push_back({m.to.x, m.to.y});
            for (const auto &q : {m.from, m.to}) {
                if (!a.hasBounds) {
                    a.minX = a.maxX = q.x, a.minY = a.maxY = q.y;
                    a.hasBounds = true;
                }
                a.minX = std::min(a.minX, q.x), a.maxX = std::max(a.maxX, q.x);
                a.minY = std::min(a.minY, q.y), a.maxY = std::max(a.maxY, q.y);
            }
        }
        out.push_back(a);
    }
    return out;
}

std::vector<calib::Notice> calibrationNotices(const cam::PostResult &r, const ProjectModel &model)
{
    auto out = calib::correctionNotices(model.calibration(), jobAreas(r));
    // Doble cara (Etapa H): fiduciales taladrados desde arriba antes del volteo, alineación, patrón
    calib::DoubleSidePlan p;
    p.doubleSided = model.workBoard().sides == board::Sides::Double;
    p.fiducialCount = static_cast<int>(model.calibration().fiducials.positions.size());
    p.align = model.calibration().settings.align;
    p.shareAlignment = model.calibration().settings.shareAlignment;
    for (const auto &f : r.files)
        (f.side == board::MachiningSide::Top ? p.hasTopWork : p.hasBottomWork) = true;
    int firstBottom = -1, fiducialTop = -1;
    for (int i = 0; i < model.operationCount(); ++i) {
        const auto &s = model.operation(i).spec;
        if (!s.enabled || s.isPause())
            continue;
        if (s.side == board::MachiningSide::Bottom && firstBottom < 0)
            firstBottom = i;
        if (s.type == cam::OperationType::Fiducials && s.side == board::MachiningSide::Top && fiducialTop < 0)
            fiducialTop = i;
    }
    p.fiducialsDrilledFromTop = fiducialTop >= 0;
    p.fiducialsBeforeFlip = fiducialTop < 0 || firstBottom < 0 || fiducialTop < firstBottom;
    const auto ds = calib::doubleSideNotices(p, model.calibration().fiducials, model.workBoard());
    out.insert(out.end(), ds.begin(), ds.end());
    return out;
}

int applyCalibration(cam::PostResult &r, const ProjectModel &model)
{
    int n = 0;
    for (auto &f : r.files) {
        const bool laser = f.tool.type == tools::ToolType::Laser;
        const calib::Corrections c = calib::correctionsFor(model.calibration(), f.side, laser);
        if (!c.any())
            continue;
        const calib::CorrectedProgram cp = calib::applyCorrections(f.text, c);
        if (!cp.ok()) {
            // Un archivo que no se puede corregir no bloquea el trabajo: ese va sin corregir (aviso) y
            // los demás sí llevan sus correcciones
            for (const auto &d : cp.diagnostics)
                if (d.severity == Severity::Error)
                    r.diagnostics.push_back({Severity::Warning, 0, f.name + ", línea " + std::to_string(d.line) + ": " + d.message});
            r.diagnostics.push_back({Severity::Warning, 0, f.name + ": SE ENVÍA SIN CORREGIR (ni mapa de alturas ni alineación)"});
            continue;
        }
        for (const auto &d : cp.diagnostics)
            r.diagnostics.push_back({d.severity, 0, f.name + ", línea " + std::to_string(d.line) + ": " + d.message});
        f.text = cp.text;
        const gcode::Program p = gcode::parseProgram(f.text, {});
        f.lines = static_cast<int>(std::count(f.text.begin(), f.text.end(), '\n'));
        if (p.totalSeconds > 0)
            f.estimatedSeconds = p.totalSeconds;
        ++n;
        if (c.heightMap)
            r.diagnostics.push_back({Severity::Info, 0, f.name + ": mapa de alturas aplicado (Z corregida de "
                                                            + gcode::formatNumber(cp.minDz, 3) + " a "
                                                            + gcode::formatNumber(cp.maxDz, 3) + " mm)"});
        if (c.align)
            r.diagnostics.push_back({Severity::Info, 0, f.name + (laser && model.calibration().side(f.side).laserEdges.measured
                                                                      ? ": alineación del láser aplicada (giro "
                                                                      : ": alineación aplicada (giro ")
                                                            + gcode::formatNumber(c.rigid.angleDeg(), 3) + "°, desplazamiento X"
                                                            + gcode::formatNumber(c.rigid.tx, 3) + " Y"
                                                            + gcode::formatNumber(c.rigid.ty, 3) + ")"});
    }
    return n;
}

QString defaultProgramName(const ProjectModel &model)
{
    const QString f = model.filePath();
    return f.isEmpty() ? QStringLiteral("programa") : QFileInfo(f).completeBaseName();
}

QString jobReadme(const cam::PostResult &r, const QString &programName)
{
    QString t;
    t += QStringLiteral("Adza PCB Studio - trabajo «%1»\r\n").arg(programName);
    t += QStringLiteral("%1 archivo(s) de G-code para GRBL 1.1. Ejecútelos EN ESTE ORDEN.\r\n").arg(r.files.size());
    t += QStringLiteral("Ningún archivo contiene pausas: entre uno y otro haga lo que se indica.\r\n\r\n");
    t += QStringLiteral("ANTES DE EMPEZAR: zona de trabajo despejada, placa bien sujeta, protección ocular,\r\n"
                        "paro de emergencia al alcance. X0 Y0 = esquina inferior izquierda del material;\r\n"
                        "Z0 = superficie del cobre.\r\n\r\n");
    double total = 0;
    for (const auto &f : r.files) {
        t += QStringLiteral("%1. %2  (%3, %4)\r\n")
                 .arg(f.index + 1)
                 .arg(QString::fromStdString(f.name), QString::fromStdString(f.title),
                      QString::fromStdString(gcode::formatDuration(f.estimatedSeconds)));
        t += QStringLiteral("   Herramienta: %1\r\n").arg(QString::fromStdString(f.firstTool));
        if (!f.beforeRunning.empty())
            t += QStringLiteral("   Antes: %1\r\n").arg(QString::fromStdString(f.beforeRunning));
        total += f.estimatedSeconds;
    }
    t += QStringLiteral("\r\nTiempo de máquina estimado: %1 (sin contar los cambios).\r\n")
             .arg(QString::fromStdString(gcode::formatDuration(total)));
    return t;
}

bool writeGcodeZip(const cam::PostResult &r, const QString &zipPath, const QString &programName, QString *error)
{
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0)) {
        if (error)
            *error = QStringLiteral("No se pudo crear el ZIP");
        return false;
    }
    bool ok = true;
    const QByteArray readme = jobReadme(r, programName).toUtf8();
    ok = ok && mz_zip_writer_add_mem(&zip, "LEEME.txt", readme.constData(), static_cast<size_t>(readme.size()), MZ_DEFAULT_COMPRESSION);
    for (const auto &f : r.files)
        ok = ok && mz_zip_writer_add_mem(&zip, f.name.c_str(), f.text.data(), f.text.size(), MZ_DEFAULT_COMPRESSION);
    void *buf = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
    const QByteArray bytes = ok ? QByteArray(static_cast<const char *>(buf), static_cast<qsizetype>(size)) : QByteArray();
    mz_zip_writer_end(&zip);
    if (buf)
        mz_free(buf);
    if (!ok) {
        if (error)
            *error = QStringLiteral("Error al comprimir");
        return false;
    }
    QSaveFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size() || !out.commit()) {
        if (error)
            *error = QStringLiteral("%1: %2").arg(zipPath, out.errorString());
        return false;
    }
    return true;
}

QStringList writeGcodeFiles(const cam::PostResult &r, const QString &directory, const QString &programName, QString *error)
{
    QStringList written;
    QDir dir(directory);
    for (const auto &f : r.files) {
        const QString path = dir.filePath(QString::fromStdString(f.name));
        QSaveFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
            if (error)
                *error = QStringLiteral("%1: %2").arg(path, out.errorString());
            return written;
        }
        out.write(QByteArray::fromStdString(f.text));
        if (!out.commit()) {
            if (error)
                *error = QStringLiteral("%1: %2").arg(path, out.errorString());
            return written;
        }
        written << path;
    }
    // Instrucciones del trabajo junto a los archivos
    if (!r.files.empty()) {
        const QString path = dir.filePath(programName + QStringLiteral("_LEEME.txt"));
        QSaveFile out(path);
        if (out.open(QIODevice::WriteOnly)) {
            out.write(jobReadme(r, programName).toUtf8());
            if (out.commit())
                written << path;
        }
    }
    return written;
}

} // namespace adza::app
