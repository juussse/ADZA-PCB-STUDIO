// SPDX-License-Identifier: MIT
// Pruebas del corte por secciones (v0.11): trayectorias, reparto entre secciones, fiduciales,
// programa de cada sección y la unión de lo cortado en una placa simulada.
#include <doctest.h>

#include "calib/Calibration.h"
#include "calib/ProbeRoutines.h"
#include "calib/Sections.h"
#include "gcode/GcodeProgram.h"
#include "gcode/Transform.h"
#include "sim/VirtualCnc.h"

#include <cmath>
#include <map>

using namespace adza;

namespace {
constexpr double kPi = 3.14159265358979323846;

/// Programa sobre una placa de 450 × 280 mm: una rejilla de 6 × 4 cuadrados de 24 mm (cada uno
/// una trayectoria con una esquina en arco), un tramo que pasa por encima del fiducial 3 y una
/// ranura corta. Todo cabe en alguna de las cuatro secciones.
std::string bigProgram()
{
    std::string g = "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n";
    char b[160];
    for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 6; ++i) {
            const double x = 20 + i * 72, y = 20 + j * 66;
            std::snprintf(b, sizeof b,
                          "G0 X%.3f Y%.3f\nG1 Z-1 F300\nG1 X%.3f F900\nG1 Y%.3f\nG3 X%.3f Y%.3f I-4 J0\nG1 X%.3f\nG1 Y%.3f\nG0 Z5\n",
                          x, y, x + 24, y + 20, x + 20, y + 24, x, y);
            g += b;
        }
    // Pasa por el fiducial 3 (248, 190): solo en la última sección
    g += "G0 X235 Y185\nG1 Z-0.5 F300\nG1 X261 Y195 F900\nG0 Z5\n";
    g += "G0 X300 Y240\nG1 Z-2 F300\nG1 X330 F600\nG0 Z5\nM5\nM30\n";
    return g;
}

calib::SectionPlan fourSections()
{
    calib::SectionPlan plan;
    plan.enabled = true;
    plan.sectionW = 250, plan.sectionH = 160;
    plan.fiducialDiameter = 6;
    plan.fiducials = {{212, 131}, {284, 131}, {248, 190}};
    for (auto o : {geo::Point{0, 0}, geo::Point{200, 0}, geo::Point{0, 120}, geo::Point{200, 120}}) {
        calib::Section s;
        s.x0 = o.x, s.y0 = o.y, s.w = 250, s.h = 160;
        plan.sections.push_back(s);
    }
    return plan;
}

std::vector<char> hazards(const std::vector<calib::Trajectory> &all, const gcode::Program &p, const calib::SectionPlan &plan)
{
    std::vector<char> h;
    for (const auto &t : all)
        h.push_back(calib::destroysFiducial(t, p, plan.fiducials, plan.fiducialDiameter) ? 1 : 0);
    return h;
}

/// Trayectorias de la sección `k` en el orden de corte: las normales y, al final, las que pasan
/// por un fiducial.
std::vector<int> idsOf(const calib::SectionAssignment &a, int k, const std::vector<char> &hz)
{
    std::vector<int> ids, last;
    for (size_t i = 0; i < a.owner.size(); ++i)
        if (a.owner[i] == k)
            (hz[i] ? last : ids).push_back(static_cast<int>(i));
    ids.insert(ids.end(), last.begin(), last.end());
    return ids;
}

struct Seg {
    double ax, ay, bx, by;
};

/// Tramos dentro del material de un programa (opcionalmente llevados con `toBoard`).
template <class F>
std::vector<Seg> cuts(const gcode::Program &p, F toBoard)
{
    std::vector<Seg> out;
    for (const auto &m : p.moves)
        if (std::min(m.from.z, m.to.z) < -1e-4) {
            double ax, ay, bx, by;
            toBoard(m.from.x, m.from.y, ax, ay);
            toBoard(m.to.x, m.to.y, bx, by);
            out.push_back({ax, ay, bx, by});
        }
    return out;
}

/// ¿Cada tramo del original aparece exactamente una vez en lo cortado (a menos de `tol`)?
bool sameCuts(const std::vector<Seg> &orig, const std::vector<Seg> &cut, double tol, std::string *why)
{
    if (orig.size() != cut.size()) {
        *why = "tramos: original " + std::to_string(orig.size()) + ", cortados " + std::to_string(cut.size());
        return false;
    }
    std::vector<char> used(cut.size(), 0);
    for (size_t i = 0; i < orig.size(); ++i) {
        bool found = false;
        for (size_t k = 0; k < cut.size() && !found; ++k) {
            if (used[k])
                continue;
            const auto &a = orig[i], &b = cut[k];
            if (std::hypot(a.ax - b.ax, a.ay - b.ay) < tol && std::hypot(a.bx - b.bx, a.by - b.by) < tol)
                used[k] = 1, found = true;
        }
        if (!found) {
            *why = "el tramo " + std::to_string(i) + " del original no se cortó (o se cortó desplazado)";
            return false;
        }
    }
    return true;
}
} // namespace

TEST_CASE("0.11.0: trayectorias, reparto entre secciones sin traslape, fiduciales y comprobaciones")
{
    const std::string text = bigProgram();
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    REQUIRE(prog.ok());
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    REQUIRE(all.size() == 26);
    CHECK(all[0].bounds.minX == doctest::Approx(20 - 3.175 / 2));
    CHECK(all[0].feed == doctest::Approx(300));
    CHECK(all[0].spindle == doctest::Approx(12000));
    auto plan = fourSections();
    const auto hz = hazards(all, prog, plan);
    CHECK(hz[24] == 1);   // el tramo que pasa por el fiducial 3
    CHECK(std::count(hz.begin(), hz.end(), 1) == 1);
    const auto a = calib::assignSections(plan, all, hz);
    CHECK(a.unplaceable.empty());
    CHECK(a.owner[24] == 3);   // apartado para la última sección
    int total = 0;
    for (int n : a.perSection)
        total += n;
    CHECK(total == 26);   // cada trayectoria en una sola sección
    // Lo que no cabe en ninguna se señala
    {
        calib::SectionPlan small = plan;
        small.sections.resize(1);
        const auto b = calib::assignSections(small, all, hz);
        CHECK_FALSE(b.unplaceable.empty());
        CHECK(std::find(b.unplaceable.begin(), b.unplaceable.end(), 24) != b.unplaceable.end());
    }
    // Plan correcto para una máquina de 300 × 200 mm
    auto d = calib::checkSectionPlan(plan, 450, 280, 300, 200);
    CHECK_FALSE(hasErrors(d));
    // Sección mayor que el recorrido; fiduciales lejos (no se alcanzan desde una sección); dos fiduciales
    {
        auto big = plan;
        big.sectionW = 320;
        CHECK(hasErrors(calib::checkSectionPlan(big, 450, 280, 300, 200)));
        auto far = plan;
        far.fiducials[1] = {420, 131};
        const auto df = calib::checkSectionPlan(far, 450, 280, 300, 200);
        REQUIRE(hasErrors(df));
        bool reach = false;
        for (const auto &x : df)
            reach = reach || x.message.find("no se alcanzan los tres fiduciales") != std::string::npos;
        CHECK(reach);
        auto two = plan;
        two.fiducials.pop_back();
        CHECK(hasErrors(calib::checkSectionPlan(two, 450, 280, 300, 200)));
        auto line = plan;
        line.fiducials = {{212, 131}, {250, 131}, {284, 132}};
        CHECK(hasErrors(calib::checkSectionPlan(line, 450, 280, 300, 200)));
    }
    // Programa de una sección: entra en cada trayectoria desde arriba con su avance
    const auto ids = idsOf(a, 0, hz);
    const auto sp = calib::sectionProgram(text, prog, all, ids);
    REQUIRE_FALSE(hasErrors(sp.diagnostics));
    const auto sprog = gcode::parseProgram(sp.text, gcode::MotionLimits{});
    INFO(sp.text.substr(0, 400));
    CHECK(sprog.ok());
    CHECK(sp.lineTrajectory.size() + 1 >= static_cast<size_t>(sprog.lineCount));   // (la última línea vacía)
    // Pulgadas o incremental: no
    CHECK(hasErrors(calib::sectionProgram("G20 G90\nG1 X1 Z-1 F100\n", prog, all, {}).diagnostics));
    // Hechas hasta la última línea confirmada: solo las trayectorias confirmadas enteras
    std::vector<char> confirmed(sp.lineTrajectory.size(), 0);
    int firstTwoEnd = 0;
    for (size_t i = 0; i < sp.lineTrajectory.size(); ++i)
        if (sp.lineTrajectory[i] == ids[1])
            firstTwoEnd = static_cast<int>(i);
    for (int i = 0; i <= firstTwoEnd + 3; ++i)   // y un poco de la tercera
        confirmed[static_cast<size_t>(i)] = 1;
    const auto doneIds = calib::trajectoriesConfirmed(sp, confirmed);
    CHECK(doneIds == std::vector<int>{ids[0], ids[1]});
}

TEST_CASE("0.11.0: placa simulada de 450 × 280 en cuatro secciones: la unión de lo cortado es el programa original")
{
    const std::string text = bigProgram();
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    auto plan = fourSections();
    const auto hz = hazards(all, prog, plan);
    plan.done.assign(all.size(), 0);
    // La máquina: placa de madera de 18 mm con los tres fiduciales ya taladrados
    sim::VirtualWorld w;
    w.width = 450, w.height = 280, w.thickness = 18;
    w.surfaceZ = -50;
    w.copperOnTop = false;
    for (const auto &f : plan.fiducials)
        w.holes.push_back({f.x, f.y, plan.fiducialDiameter});
    sim::VirtualCnc m(w);
    auto probe = machine::default3DProbe();
    m.setTool(sim::VirtualProbe::Ball3D, probe.tipDiameter / 2, probe.zOffset + 0.37);
    calib::VirtualCncIO io(m);
    // Colocaciones reales de la placa (cada vez se mueve y queda algo girada y desplazada)
    const double angles[4] = {0.35, -0.42, 0.18, -0.27};
    const geo::Point errs[4] = {{0.8, -0.6}, {-1.1, 0.4}, {0.5, 0.9}, {-0.7, -1.2}};
    std::vector<Seg> cutBoard;
    std::vector<int> cutCount(all.size(), 0);
    for (int k = 0; k < 4; ++k) {
        const auto &sec = plan.sections[static_cast<size_t>(k)];
        // El operador pone X0 Y0 «en la esquina de la sección»: en realidad, con un error
        const double wx = 20, wy = 15;
        w.angleDeg = angles[k];
        const double a = angles[k] * kPi / 180;
        // La esquina de la sección queda en (wx, wy) + error de máquina
        w.cornerX = wx + errs[k].x - (std::cos(a) * sec.x0 - std::sin(a) * sec.y0);
        w.cornerY = wy + errs[k].y - (std::sin(a) * sec.x0 + std::cos(a) * sec.y0);
        m.setWorld(w);
        m.setWorkOffset(wx, wy, -50 + 0.03);
        m.setMachinePosition(wx + 10, wy + 10, -30);
        // Mide los tres fiduciales donde la colocación prevista los pone
        auto ctx = calib::RoutineContext{};
        ctx.io = &io;
        ctx.probe = probe;
        ctx.boardThickness = 18;
        ctx.startZ = 10;
        const calib::Rigid2D nominal = calib::nominalPlacement(sec);
        std::vector<geo::Point> measured;
        for (const auto &f : plan.fiducials) {
            const geo::Point guess = nominal.apply(f);
            calib::HoleParams hp;
            hp.x = guess.x, hp.y = guess.y, hp.diameter = plan.fiducialDiameter, hp.searchRadius = 3;
            const auto r = calib::probeHoleCenter(ctx, hp);
            INFO("sección ", k + 1, ": ", r.diagnostics.empty() ? std::string() : r.diagnostics.front().message);
            if (!r.ok)
                for (const auto &l : r.log)
                    MESSAGE(l);
            REQUIRE(r.ok);
            measured.push_back({r.cx, r.cy});
        }
        const auto fit = calib::fitRigid(plan.fiducials, measured);
        REQUIRE(fit.ok);
        CHECK(fit.maxResidual < 0.05);   // sin avisos: placa rígida, sonda repetible
        CHECK(fit.t.angleDeg() == doctest::Approx(angles[k]).epsilon(0.02));
        // Corta lo de esta sección, llevado a la máquina con el ajuste medido
        const auto as = calib::assignSections(plan, all, hz);
        const auto ids = idsOf(as, k, hz);
        const auto sp = calib::sectionProgram(text, prog, all, ids);
        REQUIRE_FALSE(hasErrors(sp.diagnostics));
        gcode::Affine2D af;
        const double c = std::cos(fit.t.angleRad), s = std::sin(fit.t.angleRad);
        af.a = c, af.b = -s, af.c = s, af.d = c, af.e = fit.t.tx, af.f = fit.t.ty;
        const auto placed = gcode::transformProgram(sp.text, af);
        REQUIRE_FALSE(hasErrors(placed.diagnostics));
        const auto pp = gcode::parseProgram(placed.text, gcode::MotionLimits{});
        REQUIRE(pp.ok());
        // Lo cortado, visto en la placa real (con su colocación verdadera)
        const auto got = cuts(pp, [&](double x, double y, double &u, double &v) { m.machineToBoard(x + wx, y + wy, u, v); });
        cutBoard.insert(cutBoard.end(), got.begin(), got.end());
        // En la segunda sección se interrumpe a mitad: se marcan hechas solo las confirmadas
        // enteras y el resto se corta después (en otra pasada de la misma sección)
        if (k == 1) {
            std::vector<char> confirmed(sp.lineTrajectory.size(), 0);
            for (size_t i = 0; i < confirmed.size() / 2; ++i)
                confirmed[i] = 1;
            const auto doneIds = calib::trajectoriesConfirmed(sp, confirmed);
            REQUIRE_FALSE(doneIds.empty());
            // Lo cortado de verdad hasta ahí: las trayectorias hechas (la que quedó a medias se repite)
            cutBoard.resize(cutBoard.size() - got.size());
            std::vector<char> keep(all.size(), 0);
            for (int id : doneIds)
                keep[static_cast<size_t>(id)] = 1, plan.done[static_cast<size_t>(id)] = 1;
            for (int id : doneIds)
                for (size_t q = all[static_cast<size_t>(id)].firstMove; q <= all[static_cast<size_t>(id)].lastMove; ++q)
                    if (std::min(prog.moves[q].from.z, prog.moves[q].to.z) < -1e-4) {
                        const auto &mv = prog.moves[q];
                        // (el tramo cortado en la placa real coincide con el original)
                        cutBoard.push_back({mv.from.x, mv.from.y, mv.to.x, mv.to.y});
                    }
            const auto again = calib::assignSections(plan, all, hz);
            const auto rest = idsOf(again, 1, hz);
            for (int id : doneIds)
                CHECK(std::find(rest.begin(), rest.end(), id) == rest.end());
            const auto sp2 = calib::sectionProgram(text, prog, all, rest);
            const auto pp2 = gcode::parseProgram(gcode::transformProgram(sp2.text, af).text, gcode::MotionLimits{});
            const auto got2 = cuts(pp2, [&](double x, double y, double &u, double &v) { m.machineToBoard(x + wx, y + wy, u, v); });
            cutBoard.insert(cutBoard.end(), got2.begin(), got2.end());
            for (int id : rest)
                plan.done[static_cast<size_t>(id)] = 1;
        } else {
            for (int id : ids)
                plan.done[static_cast<size_t>(id)] = 1;
        }
        plan.sections[static_cast<size_t>(k)].cut = true;
    }
    // Todo hecho y la unión de lo cortado = el programa original (a menos de 0,02 mm)
    CHECK(std::count(plan.done.begin(), plan.done.end(), 1) == static_cast<long>(all.size()));
    const auto orig = cuts(prog, [](double x, double y, double &u, double &v) { u = x, v = y; });
    std::string why;
    INFO(why);
    CHECK(sameCuts(orig, cutBoard, 0.02, &why));
    INFO(why);
}
