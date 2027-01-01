// SPDX-License-Identifier: MIT
// Pruebas del corte por secciones (v0.11): trayectorias, reparto entre secciones, fiduciales,
// programa de cada sección y la unión de lo cortado en una placa simulada.
#include <doctest.h>

#include "calib/Calibration.h"
#include "calib/ProbeRoutines.h"
#include "calib/Sections.h"
#include "calib/GcodeCorrector.h"
#include "gcode/GcodeProgram.h"
#include "gcode/StandardJob.h"
#include "gcode/Tabs.h"
#include "gcode/Transform.h"
#include "sim/MaterialSim.h"
#include "sim/VirtualCnc.h"

#include <cmath>
#include <map>
#include <set>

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
            (a.pieces[i].hazard ? last : ids).push_back(static_cast<int>(i));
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
    const auto a = calib::assignSections(plan, all, {&prog});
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
        const auto b = calib::assignSections(small, all, {&prog});
        CHECK_FALSE(b.unplaceable.empty());
        // (ahora se parten en el borde: lo que queda fuera de la única sección, sin sección)
        bool t24 = false;
        for (int id : b.unplaceable)
            t24 = t24 || b.pieces[static_cast<size_t>(id)].trajectory == 24;
        CHECK(t24);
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
        // Desde la v0.11.13, en línea valen (el ajuste es rígido): solo cuenta la separación
        CHECK_FALSE(hasErrors(calib::checkSectionPlan(line, 450, 280, 300, 200)));
        line.fiducials = {{212, 131}, {216, 131}, {219, 132}};
        CHECK(hasErrors(calib::checkSectionPlan(line, 450, 280, 300, 200)));
    }
    // Programa de una sección: entra en cada trayectoria desde arriba con su avance
    const auto ids = idsOf(a, 0, hz);
    const auto sp = calib::sectionProgram(text, prog, all, a.pieces, ids);
    REQUIRE_FALSE(hasErrors(sp.diagnostics));
    const auto sprog = gcode::parseProgram(sp.text, gcode::MotionLimits{});
    INFO(sp.text.substr(0, 400));
    CHECK(sprog.ok());
    CHECK(sp.lineTrajectory.size() + 1 >= static_cast<size_t>(sprog.lineCount));   // (la última línea vacía)
    // Pulgadas o incremental: no
    CHECK(hasErrors(calib::sectionProgram("G20 G90\nG1 X1 Z-1 F100\n", prog, all, a.pieces, {}).diagnostics));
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
        ctx.surfaceSearch = 40;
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
        const auto as = calib::assignSections(plan, all, {&prog});
        const auto ids = idsOf(as, k, hz);
        const auto sp = calib::sectionProgram(text, prog, all, as.pieces, ids);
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
            const auto again = calib::assignSections(plan, all, {&prog});
            const auto rest = idsOf(again, 1, hz);
            for (int id : doneIds)
                CHECK(std::find(rest.begin(), rest.end(), id) == rest.end());
            const auto sp2 = calib::sectionProgram(text, prog, all, again.pieces, rest);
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

namespace {
/// El caso de la captura: programa de 306 mm de ancho (X −3 … 303) sobre un material de
/// 300 × 50 mm, en una 3020, con dos secciones de 280 × 180 en X −10 e X 30 (Y −10). Tres
/// trayectorias que no caben enteras en ninguna: una ranura recta, una en rampa y una con un
/// arco que cruza el borde de la primera sección.
std::string stripProgram()
{
    return "(T1 D=3.175 flat end mill)\nG21 G90 G94\nS12000 M3\nG0 Z5\n"
           "G0 X-3 Y10\nG1 Z-1 F200\nG1 X303 F800\nG0 Z5\n"
           "G0 X-3 Y25\nG1 Z-0.2 F200\nG1 X303 Z-1.5 F700\nG0 Z5\n"
           "G0 X-3 Y40\nG1 Z-0.8 F200\nG1 X260 F800\nG2 X276 Y40 I8 J0\nG1 X303\nG0 Z5\nM5\nM30\n";
}

calib::SectionPlan stripPlan(double overlap)
{
    calib::SectionPlan plan;
    plan.enabled = true;
    plan.sectionW = 280, plan.sectionH = 180, plan.overlap = overlap;
    plan.fiducials = {{60.0, 17.5}, {200.0, 17.5}, {130.0, 32.5}};
    for (double x0 : {-10.0, 30.0}) {
        calib::Section s;
        s.x0 = x0, s.y0 = -10, s.w = 280, s.h = 180;
        plan.sections.push_back(s);
    }
    return plan;
}

using Seg3 = std::array<cam::Point3, 2>;

/// ¿Cada punto de `a` (muestreado cada `step` mm) está a menos de `tol` (en 3D) de algún tramo de `b`?
bool within(const std::vector<Seg3> &a, const std::vector<Seg3> &b, double step, double tol)
{
    auto dist = [](const cam::Point3 &p, const cam::Point3 &u, const cam::Point3 &v) {
        const double dx = v.x - u.x, dy = v.y - u.y, dz = v.z - u.z, L2 = dx * dx + dy * dy + dz * dz;
        const double t = L2 > 0 ? std::clamp(((p.x - u.x) * dx + (p.y - u.y) * dy + (p.z - u.z) * dz) / L2, 0.0, 1.0) : 0.0;
        return std::sqrt(std::pow(p.x - u.x - dx * t, 2) + std::pow(p.y - u.y - dy * t, 2) + std::pow(p.z - u.z - dz * t, 2));
    };
    for (const auto &s : a) {
        const double L = std::sqrt(std::pow(s[1].x - s[0].x, 2) + std::pow(s[1].y - s[0].y, 2) + std::pow(s[1].z - s[0].z, 2));
        const int n = std::max(1, static_cast<int>(L / step));
        for (int i = 0; i <= n; ++i) {
            const double t = double(i) / n;
            const cam::Point3 p{s[0].x + (s[1].x - s[0].x) * t, s[0].y + (s[1].y - s[0].y) * t, s[0].z + (s[1].z - s[0].z) * t};
            bool ok = false;
            for (const auto &q : b)
                if (dist(p, q[0], q[1]) < tol) {
                    ok = true;
                    break;
                }
            if (!ok)
                return false;
        }
    }
    return true;
}

/// Tramos dentro del material de un programa, llevados con `back` (trabajo → placa).
std::vector<Seg3> cuts3(const gcode::Program &p, const calib::Rigid2D &back)
{
    std::vector<Seg3> out;
    for (const auto &m : p.moves)
        if (std::min(m.from.z, m.to.z) < -1e-4) {
            const auto a = back.apply(geo::Point(m.from.x, m.from.y)), b = back.apply(geo::Point(m.to.x, m.to.y));
            out.push_back({cam::Point3{a.x, a.y, m.from.z}, cam::Point3{b.x, b.y, m.to.z}});
        }
    return out;
}

double length3(const std::vector<Seg3> &v)
{
    double L = 0;
    for (const auto &s : v)
        L += std::sqrt(std::pow(s[1].x - s[0].x, 2) + std::pow(s[1].y - s[0].y, 2) + std::pow(s[1].z - s[0].z, 2));
    return L;
}
} // namespace

TEST_CASE("0.11.1: trayectorias partidas en el borde de las secciones: todo se corta, con traslape, rampa y arco")
{
    const std::string text = stripProgram();
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    REQUIRE(prog.ok());
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    REQUIRE(all.size() == 3);
    for (double overlap : {0.5, 0.0}) {
        INFO("traslape ", overlap);
        auto plan = stripPlan(overlap);
        // Que la sección salga de la placa ya no se avisa
        for (const auto &d : calib::checkSectionPlan(plan, 300, 50, 300, 200))
            CHECK(d.message.find("sale de la placa") == std::string::npos);
        const auto a = calib::assignSections(plan, all, {&prog});
        CHECK(a.unplaceable.empty());   // antes: «3 trayectoria(s) no caben enteras»
        CHECK(a.splitTrajectories.size() == 3);
        REQUIRE(a.pieces.size() == 6);
        for (size_t i = 0; i < 6; ++i) {
            CHECK_FALSE(a.pieces[i].whole);
            CHECK(a.pieces[i].section == static_cast<int>(i % 2));   // primero la sección 1, luego la 2
        }
        // Cada trozo cabe en su sección (el traslape repasa, como mucho, tanto fuera de ella)
        for (const auto &pc : a.pieces) {
            const auto &s = plan.sections[static_cast<size_t>(pc.section)];
            CHECK(pc.bounds.minX >= s.x0 - overlap - 1e-9);
            CHECK(pc.bounds.maxX <= s.x0 + s.w + 1e-9);
        }
        // El corte, en el borde de la primera sección menos el radio (X 270 − 1,5875)
        const double cutX = 270 - 3.175 / 2;
        CHECK(a.pieces[0].pts.back().x == doctest::Approx(cutX));
        CHECK(a.pieces[1].startsAtCut);
        CHECK(a.pieces[1].overlapLength == doctest::Approx(overlap));
        CHECK(a.pieces[1].pts.front().x == doctest::Approx(cutX - overlap));
        // Rampa: el segundo trozo entra a la Z que tenía el original en ese punto
        {
            const auto &r = a.pieces[3];
            const double x = r.pts.front().x;
            const double zLine = -0.2 + (x + 3) / 306 * (-1.3);
            CHECK(r.pts.front().z == doctest::Approx(zLine).epsilon(1e-6));
            const auto sp = calib::sectionProgram(text, prog, all, a.pieces, {3});
            REQUIRE_FALSE(hasErrors(sp.diagnostics));
            INFO(sp.text);
            CHECK(sp.text.find("G1 Z" + gcode::formatNumber(r.pts.front().z, 4) + " F200") != std::string::npos);
        }
        // Simulación de las dos colocaciones: cada sección con su giro y desplazamiento; lo cortado,
        // visto en la placa, es el programa (más el traslape repasado por el mismo camino)
        const calib::Rigid2D place[2] = {{0.3 * kPi / 180, 12.0, 9.0}, {-0.2 * kPi / 180, -28.0, 11.0}};
        std::vector<Seg3> cut;
        for (int k = 0; k < 2; ++k) {
            std::vector<int> ids;
            for (size_t i = 0; i < a.owner.size(); ++i)
                if (a.owner[i] == k)
                    ids.push_back(static_cast<int>(i));
            const auto sp = calib::sectionProgram(text, prog, all, a.pieces, ids);
            REQUIRE_FALSE(hasErrors(sp.diagnostics));
            gcode::Affine2D af;
            const auto &t = place[k];
            af.a = std::cos(t.angleRad), af.b = -std::sin(t.angleRad), af.c = std::sin(t.angleRad), af.d = std::cos(t.angleRad);
            af.e = t.tx, af.f = t.ty;
            const auto tr = gcode::transformProgram(sp.text, af);
            REQUIRE_FALSE(hasErrors(tr.diagnostics));
            const auto pp = gcode::parseProgram(tr.text, gcode::MotionLimits{});
            REQUIRE(pp.ok());
            const auto c = cuts3(pp, t.inverse());
            cut.insert(cut.end(), c.begin(), c.end());
        }
        const auto orig = cuts3(prog, calib::Rigid2D{});
        CHECK(within(orig, cut, 0.05, 0.003));   // todo lo del programa se cortó
        // y nada fuera de él (salvo la bajada vertical de entrada en cada corte, que no corta en planta)
        std::vector<Seg3> inPlan;
        for (const auto &c : cut)
            if (std::hypot(c[1].x - c[0].x, c[1].y - c[0].y) > 1e-6)
                inPlan.push_back(c);
        CHECK(within(inPlan, orig, 0.05, 0.003));
        // Longitud de los tramos que tocan el material: la del original + el traslape en cada uno
        // de los 3 cortes + la entrada (desde Z 0,5) del trozo que empieza en el corte y la salida
        // (hasta Z 5) del que acaba en él
        double entries = 0;
        for (const auto &pc : a.pieces) {
            if (pc.startsAtCut)
                entries += 0.5 - pc.pts.front().z;
            if (pc.endsAtCut)
                entries += 5 - pc.pts.back().z;
        }
        CHECK(length3(cut) == doctest::Approx(length3(orig) + 3 * overlap + entries).epsilon(1e-5));
    }
}

TEST_CASE("0.11.1: interrumpido a mitad de un trozo: solo se marcan los trozos confirmados enteros")
{
    const std::string text = stripProgram();
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    const auto plan = stripPlan(0.5);
    const auto a = calib::assignSections(plan, all, {&prog});
    const std::vector<int> ids = {1, 3, 5};   // los de la sección 2
    const auto sp = calib::sectionProgram(text, prog, all, a.pieces, ids);
    // Confirmado hasta la mitad de las líneas del trozo 3
    int first3 = -1, last3 = -1;
    for (size_t i = 0; i < sp.lineTrajectory.size(); ++i)
        if (sp.lineTrajectory[i] == 3) {
            if (first3 < 0)
                first3 = static_cast<int>(i);
            last3 = static_cast<int>(i);
        }
    REQUIRE(last3 > first3);
    std::vector<char> confirmed(sp.lineTrajectory.size(), 0);
    for (int i = 0; i <= (first3 + last3) / 2; ++i)
        confirmed[static_cast<size_t>(i)] = 1;
    CHECK(calib::trajectoriesConfirmed(sp, confirmed) == std::vector<int>{1});
    // Con lo hecho marcado por trozo, la sección 2 solo vuelve a cortar los que faltan
    calib::SectionPlan again = plan;
    again.done.assign(a.pieces.size(), 0);
    again.done[1] = 1;
    const auto b = calib::assignSections(again, all, {&prog});
    CHECK(b.doneCount == 1);
    CHECK(b.perSection[1] == 2);
    CHECK(b.owner[1] == -1);
    // La firma de lo hecho cambia si se mueve una sección
    calib::SectionPlan moved = plan;
    moved.sections[1].x0 += 5;
    CHECK(calib::sectionsKey("abc", plan) != calib::sectionsKey("abc", moved));
    CHECK(calib::sectionsKey("abc", plan) == calib::sectionsKey("abc", stripPlan(0.5)));
}

TEST_CASE("0.11.4: cabecera y pie de Fusion (G28 G91) y tramos de corte en G91: no bloquean, se pasan a absoluto")
{
    // Como un programa de Fusion: G28 G91 Z0 / G90 en la cabecera y en el pie, G28 G91 X0 Y0
    // al final. Una trayectoria larga (se parte entre las dos secciones) con un tramo en G91, y
    // otra corta, entera en la segunda sección, con dos tramos en G91
    const std::string text = "%\n(T1 D=3.175 flat end mill)\nG90 G94\nG17\nG21\nG28 G91 Z0\nG90\nS10000 M3\n"
                             "G0 X10 Y10\nG0 Z5\nG1 Z-1 F300\nG1 X290 F800\nG91 G1 Y8\nG90 G1 X10\nG1 Y10\nG0 Z5\n"
                             "G0 X230 Y30\nG1 Z-0.6 F300\nG91 G1 X20 F700\nG1 Y10\nG90 G1 X230\nG1 Y30\nG0 Z5\n"
                             "G28 G91 Z0\nG90\nG28 G91 X0 Y0\nG90\nM5\nM30\n%\n";
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    REQUIRE(prog.ok());
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    REQUIRE(all.size() == 2);
    const auto plan = stripPlan(0.5);
    const auto a = calib::assignSections(plan, all, {&prog});
    CHECK(a.unplaceable.empty());
    // La corta va entera en una sección (la primera que la contiene), con sus líneas en G91
    int shortPiece = -1;
    for (const auto &pc : a.pieces)
        if (pc.trajectory == 1)
            shortPiece = pc.id;
    REQUIRE(shortPiece >= 0);
    CHECK(a.pieces[static_cast<size_t>(shortPiece)].whole);
    CHECK(a.pieces[static_cast<size_t>(shortPiece)].section == 0);
    const calib::Rigid2D place[2] = {{0.25 * kPi / 180, 7.0, 4.0}, {-0.4 * kPi / 180, -31.0, 12.0}};
    std::vector<Seg3> cut;
    for (int k = 0; k < 2; ++k) {
        std::vector<int> ids;
        for (size_t i = 0; i < a.owner.size(); ++i)
            if (a.owner[i] == k)
                ids.push_back(static_cast<int>(i));
        const auto sp = calib::sectionProgram(text, prog, all, a.pieces, ids);
        const std::string why = sp.diagnostics.empty() ? std::string() : sp.diagnostics.front().message;
        INFO(why);
        REQUIRE_FALSE(hasErrors(sp.diagnostics));   // antes: «necesita coordenadas absolutas (G90)…»
        // Ni G91 ni G28 en el programa de la sección
        for (const char *w : {"G91", "G28", "G30"})
            CHECK(sp.text.find(w) == std::string::npos);
        gcode::Affine2D af;
        const auto &t = place[k];
        af.a = std::cos(t.angleRad), af.b = -std::sin(t.angleRad), af.c = std::sin(t.angleRad), af.d = std::cos(t.angleRad);
        af.e = t.tx, af.f = t.ty;
        const auto tr = gcode::transformProgram(sp.text, af);
        REQUIRE_FALSE(hasErrors(tr.diagnostics));
        const auto pp = gcode::parseProgram(tr.text, gcode::MotionLimits{});
        REQUIRE(pp.ok());
        const auto c = cuts3(pp, t.inverse());
        cut.insert(cut.end(), c.begin(), c.end());
    }
    // La unión de lo cortado = el original (en planta; las bajadas de entrada en los cortes aparte)
    const auto orig = cuts3(prog, calib::Rigid2D{});
    CHECK(within(orig, cut, 0.05, 0.003));
    std::vector<Seg3> inPlan;
    for (const auto &c : cut)
        if (std::hypot(c[1].x - c[0].x, c[1].y - c[0].y) > 1e-6)
            inPlan.push_back(c);
    CHECK(within(inPlan, orig, 0.05, 0.003));

    // Un corte en G91 sin ninguna posición absoluta antes: no se puede colocar; dice la línea
    const std::string bad = "G21\nG91\nG0 Z5\nG1 Z-6 F200\nG1 X40 F600\nG0 Z6\nG90\nM30\n";
    const auto bp = gcode::parseProgram(bad, gcode::MotionLimits{});
    const auto ball = calib::splitTrajectories(bp, 0, 0, {{1, 3.175}});
    REQUIRE(ball.size() == 1);
    calib::SectionPlan one = plan;
    one.sections[0].x0 = -100;   // que la contenga entera
    const auto ba = calib::assignSections(one, ball, {&bp});
    REQUIRE(ba.pieces.size() == 1);
    REQUIRE(ba.pieces[0].whole);
    const auto bsp = calib::sectionProgram(bad, bp, ball, ba.pieces, {0});
    REQUIRE(hasErrors(bsp.diagnostics));
    CHECK(bsp.diagnostics.front().line == 4);
    CHECK(bsp.diagnostics.front().message.rfind("Línea 4:", 0) == 0);
    CHECK(bsp.diagnostics.front().message.find("G91") != std::string::npos);
}

namespace {
/// Corta un programa en un mapa de alturas de 20 × 20 mm (celda de 0,01 mm) con la herramienta dada.
sim::HeightMap drillInMap(const std::string &text, double toolD, double thickness)
{
    sim::HeightMap hm;
    hm.reset(20, 20, thickness, 0.01, 5'000'000);
    tools::Tool t;
    t.type = tools::ToolType::EndMill;
    t.diameter = toolD;
    const auto p = gcode::parseProgram(text, gcode::MotionLimits{});
    REQUIRE(p.ok());
    for (const auto &m : p.moves)
        if (std::min(m.from.z, m.to.z) < 0)
            hm.cut(m.from, m.to, t);
    return hm;
}

/// Ancho (mm) de la fila central que llega a la profundidad `depth` y si el centro está vaciado.
double holeWidth(const sim::HeightMap &hm, double depth, bool &centerClear)
{
    const int j = static_cast<int>(10.0 / hm.cell());
    int n = 0;
    for (int i = 0; i < hm.nx(); ++i)
        n += hm.at(i, j) <= -depth + 0.005f;
    centerClear = hm.heightAt(10, 10) <= -depth + 0.005;
    return n * hm.cell();
}
} // namespace

TEST_CASE("0.11.5: taladrado de los fiduciales con fresa en hélice: diámetro y profundidad correctos, sin G91")
{
    const double depth = calib::fiducialDrillDepth(18, 1.0);
    CHECK(depth == doctest::Approx(12.0));
    calib::FiducialDrillOptions o;
    o.tool = calib::FiducialDrillOptions::Tool::EndMill;
    o.helixPitch = 0.5;
    o.feed = 300;
    // Fresa de 3,175 en agujero de 6 (un anillo) y fresa de 1 mm (varios anillos: vaciado)
    for (double toolD : {3.175, 1.0}) {
        INFO("fresa ", toolD);
        o.toolDiameter = toolD;
        Diagnostics d;
        const std::string g = calib::fiducialDrillProgram({{10.0, 10.0}}, 6.0, depth, 5.0, o, d);
        REQUIRE_FALSE(hasErrors(d));
        CHECK(g.find("G91") == std::string::npos);
        CHECK(g.find("G2 ") != std::string::npos);
        // L/D: 12 / 1 = 12 > 5: aviso; 12 / 3,175 < 5: sin aviso
        bool warnLD = false;
        for (const auto &x : d)
            warnLD = warnLD || x.message.find("fina para la profundidad") != std::string::npos;
        CHECK(warnLD == (toolD < 2.4));
        const auto hm = drillInMap(g, toolD, 18);
        bool center = false;
        CHECK(holeWidth(hm, depth, center) == doctest::Approx(6.0).epsilon(0.05 / 6));
        CHECK(center);   // sin núcleo en medio: la bola de la sonda baja
        // Profundidad: ni un pelo más
        double minZ = 0;
        for (int j = 0; j < hm.ny(); ++j)
            for (int i = 0; i < hm.nx(); ++i)
                minZ = std::min(minZ, static_cast<double>(hm.at(i, j)));
        CHECK(minZ == doctest::Approx(-depth).epsilon(1e-4));
        // Fuera del Ø 6,05 no se toca nada
        CHECK(hm.heightAt(10 + 3.06, 10) == doctest::Approx(0.0));
        CHECK(hm.heightAt(10, 10 - 3.06) == doctest::Approx(0.0));
    }
    // Fresa mayor que el agujero: error; igual: taladro directo con aviso
    {
        Diagnostics d;
        o.toolDiameter = 6.5;
        CHECK(calib::fiducialDrillProgram({{10.0, 10.0}}, 6.0, depth, 5.0, o, d).empty());
        REQUIRE(hasErrors(d));
        CHECK(d.front().message.find("mayor que los fiduciales") != std::string::npos);
    }
    {
        Diagnostics d;
        o.toolDiameter = 6.0;
        const std::string g = calib::fiducialDrillProgram({{10.0, 10.0}}, 6.0, depth, 5.0, o, d);
        CHECK_FALSE(hasErrors(d));
        CHECK(g.find("G2 ") == std::string::npos);
        bool same = false;
        for (const auto &x : d)
            same = same || x.message.find("mismo diámetro") != std::string::npos;
        CHECK(same);
    }
    // Broca: una bajada a F150, como antes
    {
        Diagnostics d;
        calib::FiducialDrillOptions b;
        const std::string g = calib::fiducialDrillProgram({{1.0, 2.0}, {3.0, 4.0}}, 6.0, depth, 5.0, b, d);
        CHECK(g.find("G1 Z-12 F150") != std::string::npos);
        CHECK(g.find("G2 ") == std::string::npos);
    }
}

TEST_CASE("0.11.8: asignar la última medición de fiduciales a otra sección sin perder nada")
{
    calib::SectionPlan p;
    p.enabled = true;
    p.fiducials = {{100, 50}, {170, 50}, {135, 110}};
    p.sections.resize(3);
    // La sección 3 ya tenía una alineación propia
    p.sections[2].fit.ok = true, p.sections[2].fit.t.tx = 7, p.sections[2].fitSource = "bordes 1a";
    std::string why;
    CHECK_FALSE(calib::assignLastMeasurement(p, 1, &why));
    CHECK(why.find("No hay") != std::string::npos);
    // Se midió con la sección 1 elegida (antes estaba sin medir)
    calib::RigidFit fit;
    fit.ok = true, fit.t.angleRad = 0.002, fit.t.tx = -3, fit.t.ty = 4, fit.maxResidual = 0.011;
    p.lastFitPrevious = p.sections[0];
    p.sections[0].fit = fit, p.sections[0].fitSource = "fiduciales";
    p.sections[0].fiducials = {{true, 1, 2, true, 6}, {true, 3, 4, true, 6}, {true, 5, 6, true, 6}};
    p.lastFit = fit, p.lastFitSection = 0, p.lastFiducials = p.sections[0].fiducials;
    p.lastWcoX = 10, p.lastWcoY = 20, p.lastWcoKnown = true;
    CHECK_FALSE(calib::assignLastMeasurement(p, 0, &why));
    REQUIRE(calib::assignLastMeasurement(p, 1, &why));
    CHECK_FALSE(p.sections[0].fit.ok);          // vuelve a como estaba: sin medir
    CHECK(p.sections[0].fiducials.empty());
    CHECK(p.sections[1].fit.ok);
    CHECK(p.sections[1].fit.maxResidual == doctest::Approx(0.011));
    CHECK(p.sections[1].fiducials.size() == 3);
    CHECK(p.sections[1].fitSource == "fiduciales");
    CHECK(p.sections[1].wcoX == 10);
    CHECK(p.lastFitSection == 1);
    CHECK(p.lastFitSource == "fiduciales de la sección 2");
    // A la 3 (que tenía la suya): la 2 vuelve a sin medir y la de la 3 queda para volver atrás
    REQUIRE(calib::assignLastMeasurement(p, 2));
    CHECK_FALSE(p.sections[1].fit.ok);
    CHECK(p.sections[2].fit.t.tx == doctest::Approx(-3));
    CHECK(p.lastFitPrevious.fitSource == "bordes 1a");
    REQUIRE(calib::assignLastMeasurement(p, 1));
    CHECK(p.sections[2].fitSource == "bordes 1a");   // recuperada
    CHECK(p.sections[2].fit.t.tx == doctest::Approx(7));
    CHECK(p.sections[1].fit.ok);
}

TEST_CASE("0.11.10: recargar un programa: lo hecho se empareja por geometría")
{
    auto prog = [](double shift) {
        std::string g = "G21 G90\nS10000 M3\nG0 Z5\n";
        char b[200];
        for (int i = 0; i < 4; ++i) {
            const double x = 10 + i * 30 + (i == 2 ? shift : 0.0);
            std::snprintf(b, sizeof b, "G0 X%.3f Y10\nG1 Z-1 F300\nG1 X%.3f F800\nG1 Y30\nG0 Z5\n", x, x + 20);
            g += b;
        }
        return gcode::parseProgram(g + "M5\nM30\n", {});
    };
    calib::SectionPlan plan;
    plan.enabled = true;
    calib::Section s;
    s.x0 = 0, s.y0 = 0, s.w = 200, s.h = 100;
    plan.sections = {s};
    auto assign = [&](const gcode::Program &p, std::vector<const gcode::Program *> &ps) {
        ps = {&p};
        return calib::assignSections(plan, calib::splitTrajectories(p, 0, 0, {}), ps);
    };
    const auto a = prog(0), same = prog(0), moved = prog(0.5), tiny = prog(0.004);
    std::vector<const gcode::Program *> pa, pb;
    const auto A = assign(a, pa);
    REQUIRE(A.pieces.size() == 4);
    const std::vector<char> done = {1, 1, 1, 0};
    {
        const auto B = assign(same, pb);
        const auto r = calib::remapDone(A, pa, done, B, pb);
        CHECK(r.same == 4);
        CHECK(r.keptDone == 3);
        CHECK(r.done == done);
        CHECK(r.changed == 0);
        CHECK(r.removed == 0);
    }
    {
        // El tercero se movió 0,5 mm: pendiente; los demás conservan su estado
        const auto B = assign(moved, pb);
        const auto r = calib::remapDone(A, pa, done, B, pb);
        CHECK(r.same == 3);
        CHECK(r.keptDone == 2);
        CHECK(r.changed == 1);
        CHECK(r.removed == 1);
        CHECK(r.lostDone == 1);
        CHECK(r.done == std::vector<char>{1, 1, 0, 0});
    }
    {
        // Menos de 0,01 mm: es la misma
        const auto B = assign(tiny, pb);
        CHECK(calib::remapDone(A, pa, done, B, pb).done == done);
    }
}

TEST_CASE("0.12.0: orden de las operaciones: consecutivas, taladros primero, lo pasante al final, menos cambios")
{
    using K = calib::OpKind;
    calib::SectionAssignment a;
    std::vector<K> kinds;
    auto add = [&](int program, double tool, int section, K kind) {
        calib::Piece pc;
        pc.id = static_cast<int>(a.pieces.size());
        pc.program = program;
        pc.toolDiameter = tool;
        pc.section = section;
        a.pieces.push_back(pc);
        a.owner.push_back(section);
        kinds.push_back(kind);
    };
    auto idsOf = [&](int k) {
        std::vector<int> ids;
        for (size_t i = 0; i < a.owner.size(); ++i)
            if (a.owner[i] == k)
                ids.push_back(static_cast<int>(i));
        std::stable_sort(ids.begin(), ids.end(), [&](int x, int y) { return a.pieces[static_cast<size_t>(x)].program < a.pieces[static_cast<size_t>(y)].program; });
        return ids;
    };
    // 1) Un programa de Fusion: T1 vaciado → T2 taladros → T1 contorno pasante, en 3 secciones
    for (int k = 0; k < 3; ++k) {
        add(0, 3.0, k, K::Other);
        add(0, 3.0, k, K::Other);
        add(0, 1.0, k, K::Drill);
        add(0, 3.0, k, K::Through);
    }
    {
        const auto g = calib::groupPieces(a, idsOf(0), 0, kinds);
        REQUIRE(g.size() == 3);   // antes (v0.11.11) se juntaba T1 vaciado + contorno: el contorno antes que los taladros
        CHECK(g[0].kind == K::Other);
        CHECK(g[0].pieces.size() == 2);
        CHECK(g[1].kind == K::Drill);
        CHECK(g[2].kind == K::Through);
        const auto order = calib::plannedCutOrder(a, 3, {0}, true, 0, idsOf, kinds);
        REQUIRE(order.size() == 9);
        for (int k = 0; k < 3; ++k) {
            CHECK(order[static_cast<size_t>(3 * k + 1)].kind == K::Drill);
            CHECK(order[static_cast<size_t>(3 * k + 2)].kind == K::Through);   // siempre al final de la sección
        }
        // 2 cambios por sección; entre secciones ninguno (acaba y empieza con T1)
        CHECK(calib::toolChanges(order) == 6);
        MESSAGE("T1 vaciado → T2 taladros → T1 contorno en 3 secciones: " << calib::toolChanges(order) << " cambios");
    }
    // 2) Su proyecto: fresado (T5 Ø3), perforaciones (T33 Ø3,5), fresado en espejo, perforaciones en
    //    espejo, en 2 secciones
    a = {};
    kinds.clear();
    for (int k = 0; k < 2; ++k) {
        add(0, 3.0, k, K::Other);
        add(1, 3.5, k, K::Drill);
        add(2, 3.0, k, K::Other);
        add(3, 3.5, k, K::Drill);
    }
    {
        const auto plain = calib::plannedCutOrder(a, 2, {}, false, 0, idsOf, kinds);   // tal cual (= v0.11.11 sin girar)
        const auto autoOrder = calib::plannedCutOrder(a, 2, {}, true, 0, idsOf, kinds);
        MESSAGE("Su proyecto: tal cual " << calib::toolChanges(plain) << " cambios, automático " << calib::toolChanges(autoOrder));
        CHECK(calib::toolChanges(plain) == 7);
        CHECK(calib::toolChanges(autoOrder) == 3);
        // Cada sección: los taladros primero (los dos programas seguidos, sin cambio) y después el fresado
        const std::vector<int> want = {1, 3, 0, 2, 1, 3, 0, 2};
        REQUIRE(autoOrder.size() == want.size());
        for (size_t i = 0; i < want.size(); ++i)
            CHECK(autoOrder[i].program == want[i]);
    }
    // 3) Un contorno pasante en un programa anterior al de los taladros: los taladros van antes
    a = {};
    kinds.clear();
    add(0, 3.0, 0, K::Through);
    add(1, 1.0, 0, K::Drill);
    {
        const auto o = calib::orderGroups(calib::groupPieces(a, idsOf(0), 0, kinds), true, 0);
        REQUIRE(o.size() == 2);
        CHECK(o[0].kind == K::Drill);
        CHECK(o[1].kind == K::Through);
        // A igualdad de tipo, la herramienta montada
        a = {};
        kinds.clear();
        add(0, 3.0, 0, K::Other);
        add(1, 6.0, 0, K::Other);
        CHECK(calib::orderGroups(calib::groupPieces(a, idsOf(0), 0, kinds), true, 6.0)[0].program == 1);
        CHECK(calib::orderGroups(calib::groupPieces(a, idsOf(0), 0, kinds), true, 0)[0].program == 0);
    }
    // 4) «No mezclar» sigue: ese programa en todas las secciones antes que los demás
    a = {};
    kinds.clear();
    for (int k = 0; k < 3; ++k) {
        add(0, 3.0, k, K::Other);
        add(1, 1.0, k, K::Drill);
    }
    const auto nm = calib::plannedCutOrder(a, 3, {0, 1}, true, 0, idsOf, kinds);
    REQUIRE(nm.size() == 6);
    for (size_t i = 0; i < 3; ++i) {
        CHECK(nm[i].program == 1);
        CHECK(nm[i + 3].program == 0);
    }
}

TEST_CASE("0.12.0: tipo de cada trozo por su geometría (taladro, otro, pasante)")
{
    const std::string g = "G21 G90\nS9000 M3\nG0 X10 Y10 Z5\nG1 Z-3 F200\nG0 Z5\n"     // taladro
                          "G0 X30 Y10\nG1 Z-1 F200\nG1 X60 F600\nG0 Z5\n"              // ranura
                          "G0 X10 Y40\nG1 Z-18.2 F200\nG1 X80 F600\nG0 Z5\nM5\nM30\n";   // pasante (18 mm)
    const auto prog = gcode::parseProgram(g, {});
    calib::SectionPlan plan;
    plan.enabled = true;
    calib::Section s;
    s.x0 = 0, s.y0 = 0, s.w = 200, s.h = 100;
    plan.sections = {s};
    const std::vector<const gcode::Program *> ps = {&prog};
    const auto asg = calib::assignSections(plan, calib::splitTrajectories(prog, 0, 0, {}), ps);
    REQUIRE(asg.pieces.size() == 3);
    const auto k = calib::classifyPieces(asg, ps, 18);
    CHECK(k[0] == calib::OpKind::Drill);
    CHECK(k[1] == calib::OpKind::Other);
    CHECK(k[2] == calib::OpKind::Through);
}

TEST_CASE("0.12.0: medir la pared del fiducial poco por debajo de la superficie y taladrado poco profundo")
{
    CHECK(calib::fiducialDrillDepth(18, 1.0, 1.2) == doctest::Approx(3.2));
    CHECK(calib::fiducialDrillDepth(18, 1.0) == doctest::Approx(12.0));   // lo de antes (modo PCB)
    CHECK(calib::fiducialDrillDepth(2, 1.0, 1.2) == doctest::Approx(2.3));   // como mucho, atravesar
    // Placa de 18 mm con un agujero de Ø6 taladrado 3,2 mm (en la simulación, pasante): la punta no baja
    // más de h + r = 2,2 mm bajo la superficie
    sim::VirtualWorld w;
    w.width = 200, w.height = 150, w.thickness = 18;
    w.cornerX = 10, w.cornerY = 10, w.angleDeg = 0.3, w.surfaceZ = -50;
    w.holes.push_back({100, 75, 6.0});
    sim::VirtualCnc m(w);
    m.setWorkOffset(10, 10, -50);
    m.setTool(sim::VirtualProbe::Ball3D, 1.0, 0.0);
    double hx, hy;
    m.boardToMachine(100, 75, hx, hy);
    m.setMachinePosition(hx - 15, hy, -42);   // la sonda encima de la placa, al lado del agujero
    calib::VirtualCncIO io(m);
    calib::RoutineContext ctx;
    ctx.io = &io;
    ctx.probe = machine::default3DProbe();
    ctx.boardThickness = 18;
    calib::HoleParams hp;
    hp.x = hx - 10 + 0.4, hp.y = hy - 10 - 0.3, hp.diameter = 6;
    hp.towardX = -1, hp.towardY = 0;
    hp.contactDepth = 1.2;
    double minTip = 1e9;
    ctx.command = [&](const std::string &, const std::string &, const std::string &, bool) { minTip = std::min(minTip, m.tipZ()); };
    const auto r = calib::probeHoleCenter(ctx, hp);
    REQUIRE(r.ok);
    CHECK(std::hypot(r.cx - (hx - 10), r.cy - (hy - 10)) < 0.01);
    CHECK(r.diameter == doctest::Approx(6.0).epsilon(0.01));
    // La parte más baja de la bola llega a 2,2 mm bajo la superficie (no a 9,5)
    CHECK(minTip > -50 - 2.2 - 0.05);
    CHECK(minTip < -50 - 2.0);
}

TEST_CASE("0.11.13: fiduciales alineados: el plan los acepta, el ajuste rígido los mide y la regla es la separación")
{
    calib::SectionPlan p;
    p.enabled = true;
    p.fiducialDiameter = 6;
    calib::Section a, b;
    a.x0 = 0, a.y0 = -5, a.w = 280, a.h = 200;
    b.x0 = 260, b.y0 = -5, b.w = 280, b.h = 200;
    p.sections = {a, b};
    // Franja de cruce de 20 mm × 190 mm: «Sugerir» los pone a lo largo de ella
    std::vector<geo::Point> s;
    REQUIRE(calib::suggestFiducialsInOverlap(p, 540, 190, s));
    REQUIRE(s.size() == 3);
    CHECK(s[0].x == doctest::Approx(270));
    CHECK(s[1].x == doctest::Approx(270));
    CHECK(s[2].y - s[0].y > 150);
    p.fiducials = {{270, 15}, {270, 95}, {270, 175}};   // exactamente en línea
    auto errors = [](const Diagnostics &d) {
        int n = 0;
        for (const auto &x : d)
            n += x.severity == Severity::Error;
        return n;
    };
    auto has = [](const Diagnostics &d, const char *t) {
        for (const auto &x : d)
            if (x.message.find(t) != std::string::npos)
                return true;
        return false;
    };
    {
        const auto d = calib::checkSectionPlan(p, 540, 190, 300, 200);
        CHECK(errors(d) == 0);
        CHECK_FALSE(has(d, "error estimado"));
        CHECK(calib::fiducialSeparation(p.fiducials) == doctest::Approx(160));
        CHECK(calib::planEdgeError(p) < 0.05);
    }
    // El ajuste rígido con puntos en línea: giro 0,4° y desplazamiento recuperados
    calib::Rigid2D t;
    t.angleRad = 0.4 * 3.14159265358979323846 / 180, t.tx = 3.2, t.ty = -1.7;
    std::vector<geo::Point> real;
    for (const auto &f : p.fiducials)
        real.push_back(t.apply(f));
    const auto fit = calib::fitRigid(p.fiducials, real);
    REQUIRE(fit.ok);
    CHECK(fit.t.angleDeg() == doctest::Approx(0.4).epsilon(1e-6));
    CHECK(fit.maxResidual < 1e-9);
    // La predicción del tercero con dos medidos (guiado)
    std::vector<calib::FiducialMeasurement> meas(3);
    meas[0] = {true, real[0].x, real[0].y, true, 6};
    meas[1] = {true, real[1].x, real[1].y, true, 6};
    const auto pr = calib::predictFiducial(p.fiducials, meas, 2);
    CHECK(std::hypot(pr.x - real[2].x, pr.y - real[2].y) < 1e-6);
    // Separación corta: aviso (no bloquea); menos de 10 mm o dos que coinciden: error
    p.fiducials = {{270, 90}, {270, 100}, {270, 108}};
    {
        const auto d = calib::checkSectionPlan(p, 540, 190, 300, 200);
        CHECK(errors(d) == 0);
        CHECK(has(d, "error estimado en el extremo"));
    }
    p.fiducials = {{270, 95}, {270, 99}, {274, 97}};
    CHECK(has(calib::checkSectionPlan(p, 540, 190, 300, 200), "menos de 10 mm"));
    p.fiducials = {{270, 20}, {270, 22}, {270, 175}};
    CHECK(has(calib::checkSectionPlan(p, 540, 190, 300, 200), "se tocan o coinciden"));
}

TEST_CASE("0.12.4: plan de corte: estrategia, orden a mano, avisos, error crítico y colocaciones")
{
    using K = calib::OpKind;
    calib::SectionAssignment a;
    std::vector<K> kinds;
    auto add = [&](int program, double tool, int section, K kind, bool hazard = false) {
        calib::Piece pc;
        pc.id = static_cast<int>(a.pieces.size());
        pc.program = program;
        pc.toolDiameter = tool;
        pc.section = section;
        pc.hazard = hazard;
        a.pieces.push_back(pc);
        a.owner.push_back(section);
        kinds.push_back(kind);
    };
    auto idsOf = [&](int k) {
        std::vector<int> ids;
        for (size_t i = 0; i < a.owner.size(); ++i)
            if (a.owner[i] == k)
                ids.push_back(static_cast<int>(i));
        return ids;
    };
    for (int k = 0; k < 3; ++k) {
        add(0, 1.0, k, K::Drill);
        add(1, 3.0, k, K::Other);
        add(2, 3.0, k, K::Through);
    }
    const std::vector<std::string> names = {"taladros.nc", "fresado.nc", "contorno.nc"};
    // Por sección: 3 colocaciones; por operación: 9 (una por operación y sección), menos cambios
    const auto bySec = calib::cutPlanSteps(a, 3, false, {}, true, 0, idsOf, kinds, names, {});
    const auto byOp = calib::cutPlanSteps(a, 3, true, {}, true, 0, idsOf, kinds, names, {});
    REQUIRE(bySec.size() == 9);
    REQUIRE(byOp.size() == 9);
    CHECK(calib::placementsOf(bySec) == 3);
    CHECK(calib::placementsOf(byOp) == 9);
    auto changes = [](const std::vector<calib::PlanStep> &s) {
        std::vector<calib::CutGroup> g;
        for (const auto &x : s)
            g.push_back(x.g);
        return calib::toolChanges(g);
    };
    CHECK(changes(bySec) == 5);   // broca → fresa en cada sección, y fresa → broca entre secciones
    CHECK(changes(byOp) == 1);
    for (int i = 0; i < 3; ++i)
        CHECK(byOp[static_cast<size_t>(i)].g.kind == K::Drill);
    for (const auto &s : bySec)
        CHECK(s.issue.empty());
    // Claves estables
    CHECK(bySec[0].key == "S0|taladros.nc|1.000|0|0");
    // A mano: el contorno de la sección 1 antes que su fresado → aviso (no bloquea)
    std::vector<std::string> keys;
    for (const auto &s : bySec)
        keys.push_back(s.key);
    std::swap(keys[1], keys[2]);
    const auto manual = calib::cutPlanSteps(a, 3, false, {}, true, 0, idsOf, kinds, names, keys);
    CHECK(manual[1].g.kind == K::Through);
    CHECK_FALSE(manual[1].issue.empty());
    CHECK_FALSE(manual[1].critical);
    // Lo que pasa por un fiducial antes de pasos de otras secciones: error crítico
    add(1, 3.0, 2, K::Other, true);
    keys.clear();
    std::string hz;
    for (const auto &s : calib::cutPlanSteps(a, 3, false, {}, true, 0, idsOf, kinds, names, {})) {
        keys.push_back(s.key);
        if (s.hazard)
            hz = s.key;
    }
    REQUIRE_FALSE(hz.empty());
    keys.erase(std::find(keys.begin(), keys.end(), hz));
    keys.insert(keys.begin(), hz);   // el del fiducial, el primero
    const auto bad = calib::cutPlanSteps(a, 3, false, {}, true, 0, idsOf, kinds, names, keys);
    CHECK(bad[0].hazard);
    CHECK(bad[0].critical);
}

TEST_CASE("0.12.5: lengüetas en un contorno pasante: número, altura, contorno cerrado y sin ellas idéntico")
{
    // Contorno de 60 × 40 en dos pasadas (Z −9 y Z −18,5) en una placa de 18 mm, y un arco
    const std::string g = "G21 G90\nS9000 M3\nG0 X10 Y10 Z5\n"
                          "G1 Z-9 F300\nX70 F800\nY50\nX10\nY10\n"
                          "G1 Z-18.5 F300\nX70 F800\nY50\nX10\nY10\nG0 Z5\nM5\nM30\n";
    gcode::TabOptions o;
    o.count = 4, o.length = 5, o.height = 1.5, o.thickness = 18, o.toolDiameter = 3;
    const auto r = gcode::addTabs(g, o);
    REQUIRE(r.tabs.size() == 4);
    CHECK(r.contours == 1);
    // La altura de la lengüeta (−18 + 1,5) sale 4 veces (solo en la pasada de −18,5)
    size_t n = 0;
    for (size_t p = r.text.find("Z-16.5"); p != std::string::npos; p = r.text.find("Z-16.5", p + 1))
        ++n;
    CHECK(n == 8);   // 4 subidas a la lengüeta + 4 tramos sobre ella
    CHECK(r.text.find("(Adza: lengüeta)") != std::string::npos);
    // El contorno sigue cerrado en XY y pasa por sus 4 esquinas en la pasada honda
    const auto prog = gcode::parseProgram(r.text, {});
    double minZ = 0;
    int corners = 0;
    for (const auto &mv : prog.moves) {
        minZ = std::min(minZ, mv.to.z);
        if (mv.to.z < -16.6)
            for (const auto &c : {geo::Point(70, 10), geo::Point(70, 50), geo::Point(10, 50), geo::Point(10, 10)})
                corners += std::hypot(mv.to.x - c.x, mv.to.y - c.y) < 1e-6;
    }
    CHECK(minZ == doctest::Approx(-18.5));
    CHECK(corners == 5);   // la bajada en (10, 10) y las 4 esquinas
    for (size_t i = 1; i < prog.moves.size(); ++i)
        CHECK(std::hypot(prog.moves[i].from.x - prog.moves[i - 1].to.x, prog.moves[i].from.y - prog.moves[i - 1].to.y) < 1e-6);
    // Cada lengüeta, en un tramo recto y lejos de las esquinas
    for (const auto &t : r.tabs) {
        const bool onEdge = std::fabs(t.y - 10) < 1e-6 || std::fabs(t.y - 50) < 1e-6 || std::fabs(t.x - 10) < 1e-6 || std::fabs(t.x - 70) < 1e-6;
        CHECK(onEdge);
        for (const auto &c : {geo::Point(70, 10), geo::Point(70, 50), geo::Point(10, 50), geo::Point(10, 10)})
            CHECK(std::hypot(t.x - c.x, t.y - c.y) > 2.5 + 1.5);
    }
    // Ningún corte baja de la lengüeta (placa más gruesa): el programa queda idéntico
    o.thickness = 30;
    const auto same = gcode::addTabs(g, o);
    CHECK(same.tabs.empty());
    CHECK(same.text == g);
}

TEST_CASE("0.12.x: mapa de alturas en el corte por secciones: en el trabajo de la colocación, arcos en tramos y líneas")
{
    const std::string text = bigProgram();
    const auto prog = gcode::parseProgram(text, gcode::MotionLimits{});
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 3.175}});
    const auto plan = fourSections();
    const auto hz = hazards(all, prog, plan);
    const auto as = calib::assignSections(plan, all, {&prog});
    const int k = 1;
    const auto ids = idsOf(as, k, hz);
    REQUIRE_FALSE(ids.empty());
    const auto sp = calib::sectionProgram(text, prog, all, as.pieces, ids);
    REQUIRE_FALSE(hasErrors(sp.diagnostics));
    // Colocación de la sección 2: girada 0,3° y desplazada (placa → trabajo)
    const double ang = 0.3 * kPi / 180;
    gcode::Affine2D af;
    af.a = std::cos(ang), af.b = -std::sin(ang), af.c = std::sin(ang), af.d = std::cos(ang), af.e = -150, af.f = 4;
    const auto tr = gcode::transformProgram(sp.text, af);
    REQUIRE_FALSE(hasErrors(tr.diagnostics));
    // Mapa medido en esta colocación (en su trabajo): plano inclinado, amplio
    calib::ProjectCalibration pc;
    pc.sections = plan;
    pc.settings.heightMap = true;
    pc.settings.segmentLength = 2;
    auto &sc = pc.side(board::MachiningSide::Top);
    auto &g = sc.heightMap;
    g.x0 = -400, g.y0 = -400, g.dx = 800, g.dy = 800, g.nx = 2, g.ny = 2;
    g.z = {0, 0.4, 0.2, 0.6};
    g.valid = {1, 1, 1, 1};
    g.refX = 0, g.refY = 0;
    std::string why;
    // Guardas: medido en otra sección, sin colocación, desactivado, otro cero XY, a medias
    sc.heightMapSection = 0;
    CHECK_FALSE(calib::sectionCorrections(pc, board::MachiningSide::Top, k, 0, 0, false, &why).any());
    CHECK_FALSE(why.empty());
    sc.heightMapSection = -1;
    CHECK_FALSE(calib::sectionCorrections(pc, board::MachiningSide::Top, k, 0, 0, false).any());
    sc.heightMapSection = k;
    pc.settings.heightMap = false;
    why = "x";
    CHECK_FALSE(calib::sectionCorrections(pc, board::MachiningSide::Top, k, 0, 0, false, &why).any());
    CHECK(why.empty());
    pc.settings.heightMap = true;
    sc.heightMapWcoKnown = true, sc.heightMapWcoX = 20, sc.heightMapWcoY = 15;
    CHECK_FALSE(calib::sectionCorrections(pc, board::MachiningSide::Top, k, 120, 15, true).any());
    g.incomplete = true;
    CHECK_FALSE(calib::sectionCorrections(pc, board::MachiningSide::Top, k, 20, 15, true).any());
    g.incomplete = false;
    const auto hc = calib::sectionCorrections(pc, board::MachiningSide::Top, k, 20, 15, true);
    REQUIRE(hc.any());
    CHECK_FALSE(hc.align);   // la alineación ya va en el ajuste de la sección
    const auto cp = calib::applyCorrections(tr.text, hc);
    REQUIRE(cp.ok());
    CHECK(cp.text.find("G2 ") == std::string::npos);
    CHECK(cp.text.find("G3 ") == std::string::npos);
    REQUIRE(cp.lineMap.size() == static_cast<size_t>(cp.linesOut));
    const auto pp = gcode::parseProgram(cp.text, gcode::MotionLimits{});
    REQUIRE(pp.ok());
    // Sin mapa, el mismo texto: las Z de corte originales. Con mapa: original + corrección en ese XY
    const auto p0 = gcode::parseProgram(tr.text, gcode::MotionLimits{});
    std::set<long> depths;
    for (const auto &mv : p0.moves)
        if (mv.kind == gcode::MoveKind::Feed && mv.to.z < -0.01)
            depths.insert(std::lround(mv.to.z * 1000));
    REQUIRE_FALSE(depths.empty());
    int checked = 0;
    for (const auto &mv : pp.moves)
        if (mv.kind == gcode::MoveKind::Feed) {
            const double z0 = mv.to.z - g.correction(mv.to.x, mv.to.y);
            if (z0 > -0.01)
                continue;
            double best = 1e9;
            for (long d : depths)
                best = std::min(best, std::fabs(z0 - d / 1000.0));
            // los tramos de bajada interpolan entre profundidades: solo se comprueban los de profundidad fija
            if (best < 0.05) {
                CHECK(best < 2e-3);
                ++checked;
            }
        }
    CHECK(checked > 50);
    CHECK(cp.maxDz > cp.minDz);
    // Líneas: resultado → girado → programa de la sección; todo confirmado = todos sus trozos hechos
    std::vector<char> confirmed(sp.lineTrajectory.size(), 0);
    for (int l : cp.lineMap) {
        const int orig = l < 1 ? 0 : tr.lineMap.empty() ? l : tr.lineMap[static_cast<size_t>(l - 1)];
        if (orig >= 1 && orig <= static_cast<int>(confirmed.size()))
            confirmed[static_cast<size_t>(orig - 1)] = 1;
    }
    CHECK(calib::trajectoriesConfirmed(sp, confirmed).size() == ids.size());
}

TEST_CASE("Secciones con láser: fiduciales finos marcados con el haz, desfase láser↔husillo y unión exacta")
{
    // Placa de 500 × 300 en dos secciones; tres taladros finos en la franja central
    calib::SectionPlan plan;
    plan.enabled = true;
    plan.fiducialKind = calib::SectionPlan::FiducialKind::LaserMark;
    plan.fiducialDiameter = 1.0;
    plan.sectionW = 280, plan.sectionH = 300;
    plan.fiducials = {geo::Point(250.0, 20.0), geo::Point(250.0, 150.0), geo::Point(250.0, 280.0)};
    calib::Section a, b;
    a.x0 = 0, a.w = 280, a.h = 300;
    b.x0 = 220, b.w = 280, b.h = 300;
    plan.sections = {a, b};

    // El láser real está a (+32,4, −18,7) del husillo; el desfase guardado tiene 0,6 mm de error
    const double trueX = 32.4, trueY = -18.7, savedX = 32.0, savedY = -18.25;
    // Dos colocaciones reales de la placa (giro + desplazamiento) que el programa no conoce
    calib::Rigid2D placeA, placeB;
    placeA.angleRad = 0.004, placeA.tx = 3.1, placeA.ty = 1.7;
    placeB.angleRad = -0.006, placeB.tx = -216.4, placeB.ty = 2.9;

    auto markAndFit = [&](const calib::Rigid2D &place) {
        // El operador centra el haz en cada taladro: el husillo queda en agujero − desfase real.
        // Se guarda posición + desfase guardado (como hace la página de calibración)
        std::vector<geo::Point> marked;
        for (const auto &f : plan.fiducials) {
            const geo::Point hole = place.apply(f);
            const geo::Point spindle(hole.x - trueX, hole.y - trueY);
            marked.push_back(geo::Point(spindle.x + savedX, spindle.y + savedY));
        }
        return calib::fitRigid(plan.fiducials, marked);
    };
    const auto fitA = markAndFit(placeA), fitB = markAndFit(placeB);
    REQUIRE(fitA.ok);
    REQUIRE(fitB.ok);
    CHECK(fitA.maxResidual < 1e-9);

    // Un punto de la unión (x = 250) cortado en las dos secciones: el haz cae en el mismo punto de
    // la placa en las dos, aunque el desfase guardado no sea el real
    for (const geo::Point q : {geo::Point(250.0, 60.0), geo::Point(230.0, 10.0), geo::Point(270.0, 295.0)}) {
        geo::Point onBoard[2];
        int n = 0;
        for (const auto &pr : {std::make_pair(fitA, placeA), std::make_pair(fitB, placeB)}) {
            const auto af = calib::sectionAffine(pr.first.t, true, savedX, savedY);
            double sx, sy;
            af.apply(q.x, q.y, sx, sy);   // donde va el husillo
            const geo::Point beam(sx + trueX, sy + trueY);   // donde cae el haz (trabajo)
            onBoard[n++] = pr.second.inverse().apply(beam);
        }
        CHECK(onBoard[0].x == doctest::Approx(q.x).epsilon(1e-9));
        CHECK(onBoard[0].y == doctest::Approx(q.y).epsilon(1e-9));
        CHECK(onBoard[1].x == doctest::Approx(q.x).epsilon(1e-9));
        CHECK(onBoard[1].y == doctest::Approx(q.y).epsilon(1e-9));
    }

    // Sin láser (husillo) el afín es el ajuste tal cual
    const auto afS = calib::sectionAffine(fitA.t, false, savedX, savedY);
    CHECK(afS.e == doctest::Approx(fitA.t.tx));
    CHECK(afS.f == doctest::Approx(fitA.t.ty));

    // El aviso de Ø grande solo con fiduciales de láser
    auto has = [](const Diagnostics &d, const std::string &s) {
        for (const auto &x : d)
            if (x.message.find(s) != std::string::npos)
                return true;
        return false;
    };
    CHECK_FALSE(has(calib::checkSectionPlan(plan, 500, 300, 300, 300), "marcados con el láser"));
    plan.fiducialDiameter = 6;
    CHECK(has(calib::checkSectionPlan(plan, 500, 300, 300, 300), "marcados con el láser"));
    plan.fiducialKind = calib::SectionPlan::FiducialKind::Probe;
    CHECK_FALSE(has(calib::checkSectionPlan(plan, 500, 300, 300, 300), "marcados con el láser"));

    CHECK(calib::fineFiducialDrillDepth(6) == doctest::Approx(6.3));
}

TEST_CASE("Secciones con láser: desfase a partir de agujeros taladrados y del haz centrado")
{
    // Tres agujeros (máquina) y el husillo con el haz centrado en cada uno
    const std::vector<geo::Point> holes = {geo::Point(100.0, 50.0), geo::Point(180.0, 120.0), geo::Point(40.0, 160.0)};
    std::vector<geo::Point> at;
    const double jit[3][2] = {{0.02, -0.01}, {-0.015, 0.02}, {0.0, -0.01}};
    for (size_t i = 0; i < 3; ++i)
        at.push_back(geo::Point(holes[i].x - 32.4 + jit[i][0], holes[i].y + 18.7 + jit[i][1]));
    auto r = calib::estimateToolOffset(holes, at);
    REQUIRE(r.ok);
    CHECK(r.n == 3);
    CHECK(r.dx == doctest::Approx(32.4).epsilon(0.002));
    CHECK(r.dy == doctest::Approx(-18.7).epsilon(0.002));
    CHECK(r.spread < 0.05);

    // Uno solo: vale (calibración con un agujero)
    r = calib::estimateToolOffset({holes[0]}, {at[0]});
    CHECK(r.ok);
    CHECK(r.spread == doctest::Approx(0));

    // La placa se movió entre taladrar y marcar uno de ellos: no se acepta
    at[1].x += 0.8;
    r = calib::estimateToolOffset(holes, at);
    CHECK_FALSE(r.ok);
    CHECK(r.message.find("dispersión") != std::string::npos);

    // Sin pares o pares desparejados
    CHECK_FALSE(calib::estimateToolOffset({}, {}).ok);
    CHECK_FALSE(calib::estimateToolOffset(holes, {at[0]}).ok);
    // Desfase absurdo
    CHECK_FALSE(calib::estimateToolOffset({geo::Point(0.0, 0.0)}, {geo::Point(-500.0, 0.0)}).ok);
}

TEST_CASE("Secciones con láser: un programa de láser a Z0 (M4) se reparte y parte entre secciones sin subir ni bajar Z")
{
    // Contorno de 460 × 100 mm cortado con láser en Z0 (dos pasadas), en una placa de 500 × 150
    std::string g = "G21 G90 G94\nG0 Z0\nM4 S0\n";
    for (int pass = 0; pass < 2; ++pass)
        g += "G0 X20 Y20\nG1 X480 Y20 S800 F600\nG1 Y120\nG1 X20\nG1 Y20\nG0 X0 Y0 S0\n";
    g += "G0 X100 Y60\nG1 X140 Y60 S600 F900\nG1 Y90\nG1 X100\nG1 Y60\nG0 X0 Y0 S0\nM5\nM30\n";
    const auto prog = gcode::parseProgram(g, gcode::MotionLimits{});
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 0.1}}, 0.1);
    // Tres trayectorias (dos pasadas del contorno y el cuadrado pequeño), aunque nunca baja de Z0
    REQUIRE(all.size() == 3);

    calib::SectionPlan plan;
    plan.enabled = true;
    plan.fiducialKind = calib::SectionPlan::FiducialKind::LaserMark;
    plan.fiducialDiameter = 1;
    plan.overlap = 0;
    plan.sectionW = 280, plan.sectionH = 150;
    plan.fiducials = {geo::Point(250.0, 5.0), geo::Point(250.0, 75.0), geo::Point(250.0, 145.0)};
    calib::Section a, b;
    a.x0 = 0, a.y0 = 0, a.w = 280, a.h = 150;
    b.x0 = 220, b.y0 = 0, b.w = 280, b.h = 150;
    plan.sections = {a, b};
    const auto as = calib::assignSections(plan, all, {&prog});
    CHECK(as.unplaceable.empty());
    CHECK_FALSE(as.splitTrajectories.empty());   // el contorno grande se parte
    for (int k = 0; k < 2; ++k) {
        std::vector<int> ids;
        for (size_t i = 0; i < as.pieces.size(); ++i)
            if (as.owner[i] == k)
                ids.push_back(static_cast<int>(i));
        REQUIRE_FALSE(ids.empty());
        const auto sp = calib::sectionProgram(g, prog, all, as.pieces, ids, 5.0);
        REQUIRE_FALSE(hasErrors(sp.diagnostics));
        CHECK(sp.text.find("M4 S") != std::string::npos);
        // Entre trozos nunca sube a Z seguro ni baja en G1: todo lo que corta, a Z0
        const auto out = gcode::parseProgram(sp.text, gcode::MotionLimits{});
        bool zOnlyCut = false, cutAbove = false;
        size_t i = 0;
        for (const auto &m : out.moves) {
            const bool last = ++i == out.moves.size();
            if (m.kind != gcode::MoveKind::Rapid && std::fabs(m.from.z - m.to.z) > 1e-9 && m.from.x == m.to.x && m.from.y == m.to.y)
                zOnlyCut = true;
            if (m.kind != gcode::MoveKind::Rapid && m.spindle > 0 && std::fabs(m.to.z) > 1e-9)
                cutAbove = true;
            if (!last && m.kind == gcode::MoveKind::Rapid && m.to.z > 1e-9 && m.from.z <= 1e-9 && m.line > 3
                && sp.lineTrajectory[static_cast<size_t>(m.line - 1)] >= 0)
                cutAbove = true;
        }
        CHECK_FALSE(zOnlyCut);
        CHECK_FALSE(cutAbove);
        CHECK(sp.text.find("G0 Z5\nM4") == std::string::npos);
    }
}

TEST_CASE("Secciones con láser: asignar la última medición a otra sección conserva que se marcó con el láser")
{
    calib::SectionPlan plan;
    plan.enabled = true;
    plan.fiducials = {geo::Point(250.0, 20.0), geo::Point(250.0, 150.0), geo::Point(250.0, 280.0)};
    plan.sections.resize(2);
    calib::RigidFit fit;
    fit.ok = true;
    fit.t.tx = 3;
    plan.sections[0].fit = fit;
    plan.sections[0].fitSource = "fiduciales (láser)";
    plan.lastFit = fit;
    plan.lastFitSection = 0;
    plan.lastFitSource = "fiduciales (láser) de la sección 1";
    plan.lastFiducials.resize(3);
    REQUIRE(calib::assignLastMeasurement(plan, 1));
    CHECK(plan.sections[1].fitSource == "fiduciales (láser)");
    CHECK(plan.lastFitSource == "fiduciales (láser) de la sección 2");
}

TEST_CASE("Secciones con láser: un láser que se enciende con M3 (como el husillo) también se reparte")
{
    // El mismo contorno, con M3 y en Z0
    std::string g = "G21 G90 G94\nG0 Z0\nM3 S0\nG0 X20 Y20\nG1 X480 Y20 S1000 F600\nG1 Y120\nG1 X20\nG1 Y20\nG0 X0 Y0 S0\nM5\nM30\n";
    auto prog = gcode::parseProgram(g, gcode::MotionLimits{});
    // Se reconoce como láser (corta con M3 sin bajar nunca de Z0); un fresado no
    CHECK(gcode::looksLikeLaser(prog));
    CHECK_FALSE(gcode::looksLikeLaser(gcode::parseProgram("G21 G90\nM3 S10000\nG0 X0 Y0 Z5\nG1 Z-1 F100\nG1 X10\nG0 Z5\nM5\n",
                                                        gcode::MotionLimits{})));
    CHECK(gcode::looksLikeLaser(gcode::parseProgram("G21 G90\nM4 S500\nG0 X0 Y0\nG1 X10 F600\nM5\n", gcode::MotionLimits{})));
    CHECK_FALSE(gcode::looksLikeLaser(gcode::parseProgram("G21 G90\nG0 X0 Y0\nG0 X10\n", gcode::MotionLimits{})));
    // Sin marcarlo como láser, M3 a Z0 no corta nada (como antes)
    CHECK(calib::splitTrajectories(prog, 0, 0, {{1, 0.1}}, 0.1).empty());
    prog.laser = true;
    const auto all = calib::splitTrajectories(prog, 0, 0, {{1, 0.1}}, 0.1);
    REQUIRE(all.size() == 1);
    CHECK(all[0].laser);
    calib::SectionPlan plan;
    plan.enabled = true;
    plan.overlap = 0;
    plan.sectionW = 280, plan.sectionH = 150;
    plan.fiducials = {geo::Point(250.0, 5.0), geo::Point(250.0, 75.0), geo::Point(250.0, 145.0)};
    calib::Section a, b;
    a.w = 280, a.h = 150;
    b.x0 = 220, b.w = 280, b.h = 150;
    plan.sections = {a, b};
    const auto as = calib::assignSections(plan, all, {&prog});
    CHECK(as.unplaceable.empty());
    CHECK_FALSE(as.splitTrajectories.empty());
    for (int k = 0; k < 2; ++k) {
        std::vector<int> ids;
        for (size_t i = 0; i < as.pieces.size(); ++i)
            if (as.owner[i] == k)
                ids.push_back(static_cast<int>(i));
        REQUIRE_FALSE(ids.empty());
        const auto sp = calib::sectionProgram(g, prog, all, as.pieces, ids, 5.0);
        REQUIRE_FALSE(hasErrors(sp.diagnostics));
        CHECK(sp.text.find("M3 S1000") != std::string::npos);   // conserva M3
        CHECK(sp.text.find("G0 Z5\nM3") == std::string::npos);  // sin subir a Z seguro entre trozos
        for (const auto &m : gcode::parseProgram(sp.text, gcode::MotionLimits{}).moves)
            if (m.kind != gcode::MoveKind::Rapid && m.spindle > 0)
                CHECK(std::fabs(m.to.z) < 1e-9);
    }
}
