// SPDX-License-Identifier: MIT
#include "GrblPost.h"

#include "../gcode/GcodeProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <sstream>

namespace adza::cam {

using gcode::asciiComment;
using gcode::formatNumber;

namespace {

const char *sideName(board::MachiningSide s) { return s == board::MachiningSide::Top ? "superior" : "inferior"; }

std::vector<std::string> wrap(const std::string &text, size_t width = 70)
{
    std::vector<std::string> out;
    std::istringstream in(text);
    std::string word, cur;
    while (in >> word) {
        if (!cur.empty() && cur.size() + 1 + word.size() > width) {
            out.push_back(cur);
            cur.clear();
        }
        cur += (cur.empty() ? "" : " ") + word;
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}

std::string slug(const std::string &s)
{
    std::string a = asciiComment(s), out;
    for (char c : a) {
        if (std::isalnum(static_cast<unsigned char>(c)))
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        else if (!out.empty() && out.back() != '_')
            out.push_back('_');
    }
    while (!out.empty() && out.back() == '_')
        out.pop_back();
    return out.substr(0, 32);
}

/// Escritor de G-code con estado modal (omite ejes y avances sin cambios).
class Writer {
public:
    explicit Writer(int decimals) : dec_(decimals) {}

    void line(const std::string &l) { o_ << l << '\n'; }
    void comment(const std::string &t)
    {
        for (const auto &w : wrap(asciiComment(t)))
            line("(" + w + ")");
    }
    std::string n(double v) const { return formatNumber(v, dec_); }

    void rapidZ(double z)
    {
        if (kz_ && std::fabs(z - z_) < 1e-9)
            return;
        line("G0 Z" + n(z));
        z_ = z;
        kz_ = true;
    }
    void rapidXY(double x, double y, const std::string &extra = {})
    {
        std::string l = "G0";
        if (!kx_ || std::fabs(x - x_) > 1e-9)
            l += " X" + n(x);
        if (!ky_ || std::fabs(y - y_) > 1e-9)
            l += " Y" + n(y);
        if (l == "G0" && extra.empty())
            return;
        line(l + extra);
        x_ = x, y_ = y, kx_ = ky_ = true;
    }
    void feed(double x, double y, double z, double f, const std::string &extra = {})
    {
        std::string l = "G1";
        bool any = false;
        if (!kx_ || std::fabs(x - x_) > 1e-9)
            l += " X" + n(x), any = true;
        if (!ky_ || std::fabs(y - y_) > 1e-9)
            l += " Y" + n(y), any = true;
        if (!kz_ || std::fabs(z - z_) > 1e-9)
            l += " Z" + n(z), any = true;
        if (!any)
            return;
        if (std::fabs(f - f_) > 1e-9) {
            l += " F" + formatNumber(f, 1);
            f_ = f;
        }
        line(l + extra);
        x_ = x, y_ = y, z_ = z, kx_ = ky_ = kz_ = true;
    }
    void spindleOn(double rpm, double dwell)
    {
        if (dir_ == 3 && std::fabs(rpm - s_) < 1e-9)
            return;
        line("M3 S" + formatNumber(rpm, 0));
        if (dwell > 0)
            line("G4 P" + formatNumber(dwell, 1));
        dir_ = 3;
        s_ = rpm;
    }
    void laserArm()
    {
        if (dir_ == 4 && s_ == 0)
            return;
        line("M4 S0");
        dir_ = 4;
        s_ = 0;
    }
    void spindleOff()
    {
        if (dir_ == 0)
            return;
        line("M5");
        dir_ = 0;
        s_ = 0;
    }
    /// S para el siguiente bloque (solo si cambia).
    std::string sWord(double s)
    {
        if (std::fabs(s - s_) < 1e-9)
            return {};
        s_ = s;
        return " S" + formatNumber(s, 0);
    }
    void forgetPosition() { kx_ = ky_ = kz_ = false; f_ = -1; }
    int spindleDir() const { return dir_; }
    double x() const { return x_; }
    double y() const { return y_; }
    std::string text() const { return o_.str(); }

private:
    std::ostringstream o_;
    int dec_;
    bool kx_ = false, ky_ = false, kz_ = false;
    double x_ = 0, y_ = 0, z_ = 0, f_ = -1, s_ = 0;
    int dir_ = 0;
};

struct PauseInfo {
    std::string title;
    std::string message;
    bool recalibrateZ = false;
    PauseReason reason = PauseReason::Manual;
    bool forced = false;
    bool automatic = false;
    int step = 0;          ///< paso de la propia pausa (0 si es obligatoria)
    int beforeStep = 0;
};

/// «Pausa: cambio de herramienta» → «cambio de herramienta»
std::string pauseTitle(const std::string &name)
{
    for (const char *pre : {"Pausa: ", "Pausa - ", "Pausa"})
        if (name.rfind(pre, 0) == 0 && name.size() > std::strlen(pre))
            return name.substr(std::strlen(pre));
    return name.empty() ? std::string("pausa") : name;
}

struct Item {
    bool isPause = false;
    PauseInfo pause;
    const OperationSpec *spec = nullptr;
    const Toolpath *tp = nullptr;
    int step = 0;
    bool firstOfOp = false;
};

std::string toolDescription(const tools::Tool &t)
{
    std::string d = t.name + " - " + tools::toolTypeName(t.type);
    switch (t.type) {
    case tools::ToolType::VBit:
        d += " " + formatNumber(t.angleDeg, 1) + "deg, punta " + formatNumber(t.tipDiameter, 3) + " mm";
        break;
    case tools::ToolType::EndMill:
    case tools::ToolType::Drill:
        d += " D" + formatNumber(t.diameter, 3) + " mm";
        break;
    case tools::ToolType::Laser:
        d += ", punto " + formatNumber(t.tipDiameter, 3) + " mm";
        break;
    }
    return d;
}

} // namespace

PostResult postProcessGrbl(const std::vector<PostStep> &steps, const board::BoardSetup &board,
                           const machine::MachineProfile &machine, const PostOptions &opt)
{
    PostResult res;
    auto err = [&](const std::string &m) { res.diagnostics.push_back({Severity::Error, 0, m}); };
    auto warn = [&](const std::string &m) { res.diagnostics.push_back({Severity::Warning, 0, m}); };
    auto info = [&](const std::string &m) { res.diagnostics.push_back({Severity::Info, 0, m}); };
    auto stepTag = [](int n) { return "Paso " + std::to_string(n) + ": "; };

    for (const auto &d : machine::validate(machine))
        if (d.severity == Severity::Error)
            err("Perfil de máquina: " + d.message);
    if (!board.stockDefined)
        err("El material bruto no está definido");

    // --- 1) Comprobaciones previas y lista plana de trayectorias y pausas ----
    std::vector<Item> items;
    int disabled = 0;
    for (const auto &st : steps) {
        if (!st.spec)
            continue;
        const auto &s = *st.spec;
        if (!s.enabled) {
            ++disabled;
            continue;
        }
        if (s.isPause()) {
            Item it;
            it.isPause = true;
            it.step = st.stepNumber;
            it.pause.title = pauseTitle(s.name);
            it.pause.message = s.pauseMessage;
            it.pause.recalibrateZ = s.recalibrateZ;
            it.pause.reason = s.pauseReason;
            it.pause.automatic = s.automatic;
            it.pause.step = st.stepNumber;
            it.pause.beforeStep = st.stepNumber + 1;
            items.push_back(std::move(it));
            continue;
        }
        if (!st.result) {
            err(stepTag(st.stepNumber) + "«" + s.name + "» no está generada (o está desactualizada): genérela antes de exportar");
            continue;
        }
        if (!st.result->ok()) {
            err(stepTag(st.stepNumber) + "«" + s.name + "» tiene errores: corríjalos antes de exportar");
            continue;
        }
        bool first = true;
        for (const auto &tp : st.result->toolpaths) {
            if (tp.empty())
                continue;
            Item it;
            it.spec = &s;
            it.tp = &tp;
            it.step = st.stepNumber;
            it.firstOfOp = first;
            first = false;
            items.push_back(it);
        }
        if (first)
            warn(stepTag(st.stepNumber) + "«" + s.name + "» no tiene trayectorias: se omite");
    }
    if (disabled)
        info(std::to_string(disabled) + " paso(s) desactivado(s): no se exportan");
    if (hasErrors(res.diagnostics))
        return res;

    // --- 2) Pausas obligatorias: nunca se cambia de herramienta o de cara sin parar
    {
        std::vector<Item> out;
        const Item *last = nullptr;     // última trayectoria
        bool pausedSince = false;
        for (auto &it : items) {
            if (it.isPause) {
                pausedSince = true;
                out.push_back(it);
                continue;
            }
            if (last) {
                const bool toolChange = last->tp->tool.id != it.tp->tool.id || last->tp->tool.type != it.tp->tool.type;
                const bool sideChange = last->spec->side != it.spec->side;
                if ((toolChange || sideChange) && !pausedSince) {
                    Item p;
                    p.isPause = true;
                    p.step = it.step;
                    p.pause.forced = true;
                    p.pause.beforeStep = it.step;
                    p.pause.recalibrateZ = toolChange;
                    p.pause.reason = toolChange ? PauseReason::ToolChange : PauseReason::SideChange;
                    p.pause.title = toolChange ? "cambio de herramienta" : "voltear la placa";
                    std::string m;
                    if (sideChange)
                        m = std::string("Voltee la placa (cara ") + sideName(last->spec->side) + " -> " + sideName(it.spec->side)
                            + ") y vuelva a registrarla. ";
                    if (toolChange)
                        m += "Retire «" + last->tp->tool.name + "» y monte «" + it.tp->tool.name + "».";
                    p.pause.message = m;
                    ++res.forcedPauses;
                    if (it.firstOfOp)
                        warn(stepTag(it.step) + "cambio de " + (toolChange ? "herramienta" : "cara")
                             + " sin pausa en la secuencia: se separa en otro archivo antes de «" + it.spec->name + "»");
                    else
                        info(stepTag(it.step) + "«" + it.spec->name + "» usa varias herramientas: archivo aparte para «"
                             + it.tp->tool.name + "»");
                    out.push_back(p);
                }
            }
            last = &it;
            pausedSince = false;
            out.push_back(it);
        }
        items = std::move(out);
    }
    if (std::none_of(items.begin(), items.end(), [](const Item &i) { return !i.isPause; })) {
        err("No hay trayectorias que exportar");
        return res;
    }

    // --- 3) Tramos ---------------------------------------------------------
    struct Segment {
        std::vector<const Item *> items;
        std::optional<PauseInfo> before;
    };
    std::vector<Segment> segs(1);
    for (const auto &it : items) {
        if (it.isPause) {
            if (!segs.back().items.empty())
                segs.push_back({});
            auto &b = segs.back().before;
            if (b) {            // pausas seguidas: se juntan los mensajes
                b->title += " + " + it.pause.title;
                b->message += (b->message.empty() ? "" : " ") + it.pause.message;
                b->recalibrateZ |= it.pause.recalibrateZ;
            } else {
                b = it.pause;
            }
            continue;
        }
        segs.back().items.push_back(&it);
    }
    {
        // Un tramo sin trayectorias (pausa al final o pausas seguidas) no genera archivo
        std::vector<Segment> kept;
        for (auto &s : segs) {
            const bool any = std::any_of(s.items.begin(), s.items.end(), [](const Item *i) { return !i->isPause; });
            if (any)
                kept.push_back(std::move(s));
            else if (s.before)
                info("La pausa «" + s.before->title + "» no va seguida de ninguna trayectoria: se omite");
        }
        segs = std::move(kept);
    }
    // Si la herramienta cambia entre dos archivos, el cambio y la recalibración
    // de Z son obligatorios aunque la pausa fuera manual o de otro motivo.
    {
        std::string prevTool;
        for (auto &s : segs) {
            const Item *firstWork = nullptr, *lastWork = nullptr;
            for (const Item *x : s.items)
                if (!x->isPause) {
                    if (!firstWork)
                        firstWork = x;
                    lastWork = x;
                }
            if (firstWork && !prevTool.empty() && firstWork->tp->tool.id != prevTool) {
                if (!s.before)
                    s.before = PauseInfo{};
                s.before->recalibrateZ = true;
                s.before->reason = PauseReason::ToolChange;
                const std::string mount = "Monte «" + firstWork->tp->tool.name + "».";
                if (s.before->message.find(firstWork->tp->tool.name) == std::string::npos)
                    s.before->message += (s.before->message.empty() ? "" : " ") + mount;
            }
            if (lastWork)
                prevTool = lastWork->tp->tool.id;
        }
    }

    const double safe = machine.safeZ;
    const double clear = std::min(opt.plungeClearance, safe);
    const double tcz = machine.toolChangeZ;
    gcode::MotionLimits lim;
    lim.maxRateXY = machine.maxFeedXY;
    lim.maxRateZ = machine.maxFeedZ;
    lim.accelXY = machine.accelXY;
    lim.accelZ = machine.accelZ;
    lim.junctionDeviation = machine.junctionDeviation;

    for (size_t si = 0; si < segs.size(); ++si) {
        const Segment &seg = segs[si];
        Writer w(opt.decimals);
        bool anyLaser = false, anyTop = false, anyBottom = false;
        std::vector<std::string> toolOrder;
        int first = 0, last = 0;
        const Item *firstItem = nullptr;

        for (const Item *it : seg.items) {
            const Toolpath &tp = *it->tp;
            const OperationSpec &s = *it->spec;
            if (!first)
                first = it->step;
            if (!firstItem)
                firstItem = it;
            last = it->step;
            const auto T = board::machiningTransform(board, s.side);
            (s.side == board::MachiningSide::Top ? anyTop : anyBottom) = true;
            if (toolOrder.empty() || toolOrder.back() != tp.tool.name)
                toolOrder.push_back(tp.tool.name);

            const tools::Tool &tool = tp.tool;
            w.comment("--------------------------------------------------");
            const std::string typeName = operationTypeName(s.type);
            w.comment("Paso " + std::to_string(it->step) + ": " + s.name
                      + (s.name == typeName ? std::string() : " [" + typeName + "]") + " - cara " + sideName(s.side));
            w.comment("Herramienta: " + toolDescription(tool));
            if (!tp.label.empty() && tp.label != tool.name)
                w.comment("Trayectoria: " + tp.label);

            if (tool.type == tools::ToolType::Laser) {
                anyLaser = true;
                const double sPow = std::clamp(tool.laserPower, 0.0, 100.0) / 100.0 * machine.effectiveLaserMaxS();
                if (sPow <= 0)
                    warn(stepTag(it->step) + "potencia del láser 0 %: no expondrá nada");
                w.comment("Laser: potencia " + formatNumber(tool.laserPower, 0) + "% = S" + formatNumber(sPow, 0) + ", F"
                          + formatNumber(tool.feedXY, 0) + ", " + std::to_string(std::max(1, tp.repeat))
                          + " repeticion[es]. Z0 = foco del laser.");
                w.spindleOff();
                w.rapidZ(0);
                w.laserArm();
                for (int rep = 0; rep < std::max(1, tp.repeat); ++rep) {
                    for (const auto &c : tp.chains) {
                        if (c.pts.size() < 2)
                            continue;
                        const auto p0 = T.apply(geo::Point(c.pts[0].x, c.pts[0].y));
                        w.rapidXY(p0.x, p0.y, w.sWord(0));
                        for (size_t k = 1; k < c.pts.size(); ++k) {
                            const auto p = T.apply(geo::Point(c.pts[k].x, c.pts[k].y));
                            w.feed(p.x, p.y, 0, tool.feedXY, w.sWord(sPow));
                        }
                        if (c.closed && c.pts.size() > 2)
                            w.feed(p0.x, p0.y, 0, tool.feedXY, w.sWord(sPow));
                    }
                }
                w.rapidXY(w.x(), w.y(), w.sWord(0));
                w.spindleOff();
                continue;
            }

            // Herramientas mecánicas
            w.comment("Prof. max " + formatNumber(tp.maxDepth(), 3) + " mm, paso " + formatNumber(tool.stepDown, 3)
                      + " mm, F" + formatNumber(tool.feedXY, 0) + " Fz" + formatNumber(tool.feedZ, 0) + ", S"
                      + formatNumber(tool.spindleRpm, 0));
            if (w.spindleDir() == 4)
                w.spindleOff();
            w.rapidZ(safe);
            w.spindleOn(tool.spindleRpm, machine.spindleSpinup);
            const double fxy = tool.feedXY, fz = tool.feedZ;
            // Altura de desplazamiento entre tramos de esta operación (la de la máquina por defecto)
            const double travel = s.travelZ > 0 ? s.travelZ : safe;
            const double clearOp = std::min(clear, travel);
            bool firstChain = true;
            for (const auto &c : tp.chains) {
                if (c.pts.empty())
                    continue;
                const auto p0 = T.apply(geo::Point(c.pts[0].x, c.pts[0].y));
                w.rapidZ(firstChain ? safe : travel);
                firstChain = false;
                w.rapidXY(p0.x, p0.y);
                if (c.pts[0].z < clearOp)
                    w.rapidZ(clearOp);
                w.feed(p0.x, p0.y, c.pts[0].z, fz);
                Point3 prev{p0.x, p0.y, c.pts[0].z};
                auto go = [&](double x, double y, double z) {
                    const double dxy = std::hypot(x - prev.x, y - prev.y), dz = z - prev.z;
                    const double f = (dz < -1e-9 && -dz > dxy) ? fz : fxy;
                    w.feed(x, y, z, f);
                    prev = {x, y, z};
                };
                for (size_t k = 1; k < c.pts.size(); ++k) {
                    const auto p = T.apply(geo::Point(c.pts[k].x, c.pts[k].y));
                    go(p.x, p.y, c.pts[k].z);
                }
                if (c.closed && c.pts.size() > 2)
                    go(p0.x, p0.y, c.pts[0].z);
            }
            // Taladros (sin ciclos fijos: GRBL no los admite)
            const bool peck = tool.stepDown > 0;
            for (const auto &h : tp.drills) {
                const auto p = T.apply(h.pos);
                w.rapidZ(firstChain ? safe : travel);
                firstChain = false;
                w.rapidXY(p.x, p.y);
                w.rapidZ(clearOp);
                if (peck && tool.stepDown < 0.8 * h.depth) {
                    const int nLev = static_cast<int>(std::ceil(h.depth / tool.stepDown - 1e-9));
                    double reached = 0;
                    for (int k = 1; k <= nLev; ++k) {
                        const double d = std::min(h.depth, k * h.depth / nLev);
                        if (k > 1) {
                            w.rapidZ(clearOp);
                            w.rapidZ(std::min(clearOp, -reached + 0.2));
                        }
                        w.feed(p.x, p.y, -d, fz);
                        reached = d;
                    }
                } else {
                    w.feed(p.x, p.y, -h.depth, fz);
                }
                w.rapidZ(travel);
            }
            w.rapidZ(safe);
        }
        // Fin del programa
        w.comment("--------------------------------------------------");
        w.comment("Fin");
        w.spindleOff();
        w.rapidZ(tcz);
        if (opt.returnToOrigin)
            w.rapidXY(0, 0);
        w.line("M2");

        const std::string body = w.text();
        gcode::Program prog = gcode::parseProgram(body, lim);
        for (const auto &d : prog.diagnostics)
            if (d.severity == Severity::Error)
                err("Error interno del postprocesador (línea " + std::to_string(d.line) + "): " + d.message);
        // Comprobación final de la envolvente de los movimientos
        if (prog.hasBounds) {
            // El corte del área de trabajo va por fuera del material (por la parte que se desecha): se permite
            // salir tanto como el radio de su fresa.
            double e = 1e-3;
            for (const auto &st : steps)
                if (st.spec && st.spec->enabled && st.spec->type == OperationType::WorkAreaCut)
                    e = std::max(e, st.spec->tool.diameter / 2 + 1e-3);
            if (prog.minX < -e || prog.minY < -e || prog.maxX > board.stockWidth + e || prog.maxY > board.stockHeight + e)
                err("Hay movimientos fuera del material (X " + formatNumber(prog.minX, 3) + " a " + formatNumber(prog.maxX, 3)
                    + ", Y " + formatNumber(prog.minY, 3) + " a " + formatNumber(prog.maxY, 3) + ")");
            if (prog.minZ < -(board.thickness + 2.0))
                err("Profundidad excesiva: Z " + formatNumber(prog.minZ, 3) + " mm con una placa de "
                    + formatNumber(board.thickness, 2) + " mm");
        }

        // Cabecera
        Writer h(opt.decimals);
        h.comment("Adza PCB Studio " + opt.appVersion + " - G-code para GRBL 1.1");
        h.comment("Programa: " + opt.programName);
        GcodeFile f;
        f.firstStep = first;
        f.lastStep = last;
        f.title = "Archivo " + std::to_string(si + 1) + " de " + std::to_string(segs.size()) + ": paso"
                  + (last != first ? "s " + std::to_string(first) + "-" + std::to_string(last) : " " + std::to_string(first));
        h.comment(f.title);
        f.index = static_cast<int>(si);
        f.count = static_cast<int>(segs.size());
        f.firstTool = toolOrder.empty() ? std::string() : toolOrder.front();
        if (firstItem) {
            f.tool = firstItem->tp->tool;
            f.hasTool = true;
            f.side = firstItem->spec->side;
            f.operation = firstItem->spec->type;
            f.hasOperation = true;
        }
        if (!opt.generatedAt.empty())
            h.comment("Generado: " + opt.generatedAt);
        h.comment("Maquina: " + machine.name + (machine.model.empty() ? std::string() : " - " + machine.model));
        h.comment("Placa: espesor " + formatNumber(board.thickness, 3) + " mm, material " + formatNumber(board.stockWidth, 3)
                  + " x " + formatNumber(board.stockHeight, 3) + " mm");
        h.comment("Origen: X0 Y0 = esquina inferior izquierda del material vista desde la cara que se mecaniza.");
        h.comment(std::string("Z0 = superficie del cobre") + (anyLaser ? "; laser: Z0 = foco del laser" : "") + ".");
        if (anyBottom)
            h.comment(board.sides == board::Sides::Double
                          ? std::string("Cara inferior: placa volteada alrededor del eje ")
                                + (board.flipAxis == board::FlipAxis::AroundY ? "Y" : "X") + "."
                          : std::string("Cara inferior de una placa de una cara: cobre hacia arriba (diseno espejado)."));

        std::string tl;
        for (size_t k = 0; k < toolOrder.size(); ++k)
            tl += (k ? ", " : "") + std::to_string(k + 1) + ". " + toolOrder[k];
        h.comment("Herramientas en orden: " + tl);
        h.comment("Tiempo estimado: " + gcode::formatDuration(prog.totalSeconds) + " (con aceleraciones)");
        h.comment("El programa no tiene pausas: los cambios de herramienta se hacen entre archivos.");
        if (seg.before) {
            f.beforeRunning = seg.before->message;
            f.pauseTitle = seg.before->title;
            f.recalibrateZ = seg.before->recalibrateZ;
            f.toolChange = seg.before->reason == PauseReason::ToolChange || seg.before->recalibrateZ;
            f.sideChange = seg.before->reason == PauseReason::SideChange;
            if (seg.before->recalibrateZ)
                f.beforeRunning += (f.beforeRunning.empty() ? "" : " ") + std::string("Fije de nuevo el cero Z con la herramienta nueva.");
            h.comment("ANTES DE EMPEZAR: " + f.beforeRunning);
        } else {
            h.comment("ANTES DE EMPEZAR: monte «" + (toolOrder.empty() ? std::string("?") : toolOrder.front())
                      + "» y fije el cero X Y en la esquina del material y Z en la superficie.");
        }
        if (anyLaser) {
            h.comment("LASER: active el modo laser de GRBL [$32=1] y use proteccion ocular. Con $32=0 el programa");
            h.comment("sigue apagando el laser en los rapidos [S0], pero parara en cada cambio de potencia.");
        }
        h.line("G21 G17 G90 G94");
        h.line("G54");
        h.line("M5");

        f.text = h.text() + body;
        f.estimatedSeconds = prog.totalSeconds;
        f.lines = static_cast<int>(std::count(f.text.begin(), f.text.end(), '\n'));
        const std::string base = opt.programName.empty() ? std::string("programa") : opt.programName;
        if (segs.size() > 1) {
            char num[24];
            std::snprintf(num, sizeof num, "%02zu", si + 1);
            const Item *firstWork = nullptr;
            for (const Item *x : seg.items)
                if (!x->isPause) {
                    firstWork = x;
                    break;
                }
            f.name = base + "_" + num + (firstWork ? "_" + slug(firstWork->spec->name) : std::string()) + ".nc";
        } else {
            f.name = base + ".nc";
        }
        if (seg.before)
            ++res.pauses;
        res.files.push_back(std::move(f));
    }

    bool laserAny = false;
    for (const auto &it : items)
        laserAny |= !it.isPause && it.tp->tool.type == tools::ToolType::Laser;
    if (laserAny)
        warn(std::string("El programa usa el láser: necesita el modo láser de GRBL ($32=1")
             + (machine.laserSharesSpindleMax ? "" : ", $30 = " + formatNumber(machine.laserMaxS, 0)) + ") y $32=0 para fresar. "
             + (machine.autoLaserMode ? "Dispositivo lo cambia solo antes de cada archivo; con otro programa de envío, "
                                        "cámbielo a mano."
                                      : "Cámbielo a mano antes de cada archivo."));
    if (res.files.size() > 1)
        info(std::to_string(res.files.size()) + " archivos: entre uno y otro se cambia de herramienta o se hace la pausa");
    return res;
}

} // namespace adza::cam
