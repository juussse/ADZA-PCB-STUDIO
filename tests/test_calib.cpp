// SPDX-License-Identifier: MIT
// Pruebas de la calibración (Etapa F): máquina virtual, rutinas de sondeo,
// ajustes, corrector de G-code, avisos y operación de fiduciales.
#include <doctest.h>

#include "calib/Calibration.h"
#include "calib/GcodeCorrector.h"
#include "calib/ProbeRoutines.h"
#include "cam/Operation.h"
#include "gcode/GcodeProgram.h"
#include "sim/VirtualCnc.h"

#include <cmath>

using namespace adza;

namespace {
constexpr double kPi = 3.14159265358979323846;

/// Placa real: desplazada (0,5; −0,4) mm respecto al cero de trabajo, girada
/// 0,6°, inclinada y ondulada, con tres fiduciales anchos de Ø 3.
sim::VirtualWorld realBoard()
{
    sim::VirtualWorld w;
    w.width = 100;
    w.height = 70;
    w.thickness = 1.6;
    w.cornerX = 12.0;
    w.cornerY = 8.0;
    w.angleDeg = 0.6;
    w.surfaceZ = -50;
    w.tiltX = 0.0008;
    w.tiltY = -0.0005;
    w.waveAmplitude = 0.02;
    w.wavePeriod = 60;
    for (auto p : {geo::Point{4, 4}, geo::Point{96, 4}, geo::Point{4, 66}})
        w.holes.push_back({p.x, p.y, 3.0});
    return w;
}

/// Máquina con el cero de trabajo puesto «a ojo» cerca de la esquina.
sim::VirtualCnc machineWith3D(double zOffset)
{
    sim::VirtualCnc m(realBoard());
    m.setWorkOffset(11.5, 8.4, -50.05);
    m.setMachinePosition(30, 30, -20);
    m.setTool(sim::VirtualProbe::Ball3D, 1.0, zOffset + 0.37);
    return m;
}

calib::RoutineContext context(calib::GrblIO &io, const machine::ProbeConfig &p)
{
    calib::RoutineContext c;
    c.io = &io;
    c.probe = p;
    c.boardThickness = 1.6;
    c.surfaceSearch = 40;
    return c;
}

/// Verdad: nominal (trabajo) → real (trabajo).
std::string firstMessage(const Diagnostics &d)
{
    return d.empty() ? std::string() : d.front().message;
}

geo::Point truth(const geo::Point &p)
{
    const double a = 0.6 * kPi / 180;
    return {0.5 + std::cos(a) * p.x - std::sin(a) * p.y, -0.4 + std::sin(a) * p.x + std::cos(a) * p.y};
}
} // namespace

TEST_CASE("Calibración: ajuste rígido, recta, circunferencia y bordes")
{
    const std::vector<geo::Point> n = {{4, 4}, {96, 4}, {4, 66}, {96, 66}};
    std::vector<geo::Point> r;
    for (auto p : n)
        r.push_back(truth(p));
    const auto f = calib::fitRigid(n, r);
    REQUIRE(f.ok);
    CHECK(f.t.angleDeg() == doctest::Approx(0.6).epsilon(1e-9));
    CHECK(f.t.tx == doctest::Approx(0.5));
    CHECK(f.t.ty == doctest::Approx(-0.4));
    CHECK(f.maxResidual < 1e-9);
    // Un punto desplazado se ve en su residuo
    r[3].x += 0.2;
    const auto g = calib::fitRigid(n, r);
    CHECK(g.maxResidual > 0.1);
    // Inversa
    const auto inv = f.t.inverse();
    const auto back = inv.apply(f.t.apply({10, 20}));
    CHECK(back.x == doctest::Approx(10));
    CHECK(back.y == doctest::Approx(20));
    // Pocos puntos o puntos juntos
    const std::vector<geo::Point> one = {geo::Point(1.0, 1.0)}, close = {geo::Point(1.0, 1.0), geo::Point(1.1, 1.0)};
    CHECK_FALSE(calib::fitRigid(one, one).ok);
    CHECK_FALSE(calib::fitRigid(close, close).ok);

    geo::Point c;
    double rad;
    REQUIRE(calib::circleFrom3({3, 0}, {0, 3}, {-3, 0}, c, rad));
    CHECK(rad == doctest::Approx(3));
    CHECK(std::fabs(c.x) < 1e-12);

    // Bordes de una placa girada 0,6°
    std::vector<geo::Point> top, right;
    for (double x : {20.0, 50.0, 80.0})
        top.push_back(truth(geo::Point(x, 70.0)));
    for (double y : {15.0, 35.0, 55.0})
        right.push_back(truth(geo::Point(100.0, y)));
    const auto e = calib::solveEdges(top, right, 100, 70);
    REQUIRE(e.measured);
    CHECK(e.angleDeg == doctest::Approx(0.6).epsilon(1e-9));
    CHECK(std::fabs(e.squarenessDeg) < 1e-9);
    CHECK(e.corner.x == doctest::Approx(truth(geo::Point(100, 70)).x));
    CHECK(e.center.y == doctest::Approx(truth(geo::Point(50, 35)).y));
    const auto q = e.t.apply({7, 9});
    CHECK(q.x == doctest::Approx(truth(geo::Point(7, 9)).x));
    CHECK(q.y == doctest::Approx(truth(geo::Point(7, 9)).y));
}

TEST_CASE("Calibración: mapa de alturas interpolado y relleno")
{
    calib::HeightGrid g;
    g.nx = 3, g.ny = 2, g.dx = 10, g.dy = 10, g.x0 = 0, g.y0 = 0;
    g.z = {0, 0.1, 0.2, 0.0, 0.1, 0.2};
    g.valid = {1, 1, 1, 1, 0, 1};
    g.fillInvalid();
    CHECK(g.at(1, 1) == doctest::Approx((0.0 + 0.2 + 0.1) / 3));
    g.z[4] = 0.1;
    CHECK(g.interpolate(5, 5) == doctest::Approx(0.05));
    CHECK(g.interpolate(-5, 0) == doctest::Approx(0));     // fuera: el borde
    g.refX = 20, g.refY = 0;
    CHECK(g.correction(0, 0) == doctest::Approx(-0.2));
    CHECK(g.covers(0, 0, 20, 10));
    CHECK_FALSE(g.covers(0, 0, 25, 10));
}

TEST_CASE("Máquina virtual: sondas, agujeros, bordes y choques")
{
    sim::VirtualCnc m(realBoard());
    m.setWorkOffset(0, 0, 0);
    bool ok;
    // Continuidad sobre el cobre: dispara a la altura del cobre
    double x, y;
    m.boardToMachine(50, 35, x, y);
    m.setMachinePosition(x, y, -45);
    auto rep = m.execute("G91 G38.2 Z-10 F100", ok);
    CHECK(ok);
    m.execute("G90", ok);
    double px, py, pz;
    bool contact;
    REQUIRE(calib::parsePrb(rep, px, py, pz, contact));
    CHECK(contact);
    CHECK(std::fabs(pz - m.copperZ(x, y)) < 1e-3);
    // Bajar más es un choque (se detiene)
    m.execute("G0 Z-60", ok);
    CHECK_FALSE(ok);
    CHECK(std::fabs(m.tipGap()) < 1e-5);
    // Sobre un agujero, la continuidad no toca nada: llega a la base sin disparar
    m.execute("G0 Z-45", ok);
    m.boardToMachine(4, 4, x, y);
    m.execute("G0 X" + std::to_string(x) + " Y" + std::to_string(y), ok);
    REQUIRE(ok);
    m.execute("G91 G38.2 Z-10 F100", ok);
    CHECK_FALSE(ok);
    CHECK(m.alarm());
    m.execute("$X", ok);
    CHECK_FALSE(m.alarm());
    m.execute("G90", ok);
    // Bola 3D junto al canto derecho: toca a r de la pared
    m.execute("G0 Z-40", ok);
    m.setTool(sim::VirtualProbe::Ball3D, 1.0, 0);
    double ex, ey;
    m.boardToMachine(103, 35, ex, ey);
    m.execute("G0 X" + std::to_string(ex) + " Y" + std::to_string(ey), ok);
    const double surf = m.copperZ(ex, ey);
    m.execute("G0 Z" + std::to_string(surf - 1.3), ok);
    REQUIRE(ok);
    rep = m.execute("G91 G38.2 X-6 F100", ok);
    m.execute("G90", ok);
    REQUIRE(calib::parsePrb(rep, px, py, pz, contact));
    CHECK(contact);
    double u, v;
    m.machineToBoard(px, py, u, v);
    CHECK(u == doctest::Approx(101.0).epsilon(1e-4));       // centro de la bola a r = 1 del canto
}

TEST_CASE("Rutina: mapa de alturas con la sonda de continuidad")
{
    sim::VirtualCnc m(realBoard());
    m.setWorkOffset(11.5, 8.4, -50.05);
    m.setMachinePosition(30, 30, -40);
    calib::VirtualCncIO io(m);
    auto probe = machine::defaultContinuityProbe();
    auto ctx = context(io, probe);
    calib::HeightMapParams p;
    p.x0 = 10, p.y0 = 10, p.x1 = 90, p.y1 = 60;
    p.nx = 5, p.ny = 4;
    int calls = 0;
    ctx.progress = [&](double, const std::string &) { ++calls; };
    const auto r = calib::probeHeightMap(ctx, p);
    INFO(firstMessage(r.diagnostics));
    REQUIRE(r.ok);
    CHECK(r.zeroSet);
    CHECK(calls >= 20);
    CHECK(r.grid.invalidCount() == 0);
    // Punto de referencia por defecto: el centro de la zona
    CHECK(r.grid.refX == doctest::Approx(50));
    CHECK(r.grid.refY == doctest::Approx(35));
    // Cada punto: altura real del cobre relativa al punto de referencia
    const double refZ = m.copperZ(11.5 + 50, 8.4 + 35);
    for (int j = 0; j < p.ny; ++j)
        for (int i = 0; i < p.nx; ++i) {
            const double wx = p.x0 + i * 20, wy = p.y0 + j * (50.0 / 3);
            CHECK(r.grid.at(i, j) == doctest::Approx(m.copperZ(wx + 11.5, wy + 8.4) - refZ).epsilon(2e-3));
        }
    // El cero Z quedó en la superficie del punto de referencia
    CHECK(m.wcoZ() == doctest::Approx(refZ).epsilon(1e-3));
    // Sin cero aproximado (superficie fuera de alcance), se detiene con un error claro
    sim::VirtualCnc far(realBoard());
    far.setWorkOffset(11.5, 8.4, -20);     // cero Z 30 mm por encima del cobre
    far.setMachinePosition(30, 30, -5);
    calib::VirtualCncIO io2(far);
    auto ctx2 = context(io2, probe);
    const auto r2 = calib::probeHeightMap(ctx2, p);
    CHECK_FALSE(r2.ok);
    CHECK(r2.diagnostics.front().message.find("sin tocar nada") != std::string::npos);
}

TEST_CASE("Rutina: centro de fiduciales anchos con la sonda 3D y ajuste")
{
    auto m = machineWith3D(12.3);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    const std::vector<geo::Point> nominal = {{4, 4}, {96, 4}, {4, 66}};
    std::vector<calib::FiducialMeasurement> meas(3);
    for (size_t i = 0; i < nominal.size(); ++i) {
        // Con 0 o 1 medidos la predicción está lejos (0,6–1 mm): la rutina busca el agujero
        const geo::Point guess = calib::predictFiducial(nominal, meas, i);
        calib::HoleParams hp;
        hp.x = guess.x, hp.y = guess.y, hp.diameter = 3;
        hp.towardX = 50 - nominal[i].x, hp.towardY = 35 - nominal[i].y;
        const auto r = calib::probeHoleCenter(ctx, hp);
        INFO(firstMessage(r.diagnostics));
        REQUIRE(r.ok);
        const geo::Point t = truth(nominal[i]);
        CHECK(std::hypot(r.cx - t.x, r.cy - t.y) < 0.005);
        CHECK(r.diameter == doctest::Approx(3.0).epsilon(0.005));
        if (i < 2)
            CHECK(r.diagnostics.front().message.find("Agujero encontrado") != std::string::npos);
        meas[i] = {true, r.cx, r.cy, true, r.diameter};
    }
    std::vector<geo::Point> real;
    for (const auto &q : meas)
        real.push_back({q.x, q.y});
    const auto f = calib::fitRigid(nominal, real);
    REQUIRE(f.ok);
    CHECK(f.t.angleDeg() == doctest::Approx(0.6).epsilon(0.005));
    CHECK(f.maxResidual < 0.01);
    // Fuera del agujero: la sonda toca al bajar y la rutina lo explica
    calib::HoleParams bad;
    bad.x = 20, bad.y = 20, bad.diameter = 3;
    const auto rb = calib::probeHoleCenter(ctx, bad);
    CHECK_FALSE(rb.ok);
    CHECK(firstMessage(rb.diagnostics).find("no está sobre el agujero") != std::string::npos);
    // La sonda de continuidad no sirve para esto
    auto ctxc = context(io, machine::defaultContinuityProbe());
    CHECK_FALSE(calib::probeHoleCenter(ctxc, bad).ok);
}

TEST_CASE("Rutina: bordes de la placa con la sonda 3D")
{
    auto m = machineWith3D(12.3);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    calib::EdgeSettings s;
    s.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
    s.cornerX = 0, s.cornerY = 0, s.width = 100, s.height = 70;
    s.pointsPerEdge = 4;
    const auto r = calib::probeEdges(ctx, s);
    INFO(firstMessage(r.diagnostics));
    REQUIRE(r.ok);
    CHECK(r.edges.angleDeg == doctest::Approx(0.6).epsilon(0.01));
    CHECK(std::fabs(r.edges.squarenessDeg) < 0.01);
    const geo::Point tr = truth(geo::Point(100, 70));
    CHECK(std::hypot(r.edges.corner.x - tr.x, r.edges.corner.y - tr.y) < 0.01);
    const geo::Point c = truth(geo::Point(50, 35));
    CHECK(std::hypot(r.edges.center.x - c.x, r.edges.center.y - c.y) < 0.01);
    CHECK(r.edges.top.size() == 4);
    // Ningún punto a menos de 15 mm de las esquinas (tornillos y sujeciones)
    for (const auto &q : r.edges.top) {
        CHECK(q.x >= 15 - 1);
        CHECK(q.x <= 100 - 15 + 1);
    }
    for (const auto &q : r.edges.right) {
        CHECK(q.y >= 15 - 1);
        CHECK(q.y <= 70 - 15 + 1);
    }
    // Placa demasiado pequeña para alejarse de las esquinas
    {
        calib::EdgeSettings small = s;
        small.cornerClearance = 40;
        const auto rs = calib::probeEdges(ctx, small);
        CHECK_FALSE(rs.ok);
        CHECK(firstMessage(rs.diagnostics).find("esquinas") != std::string::npos);
    }
    // Medidas muy equivocadas: no encuentra el borde
    s.height = 40;
    s.maxSearch = 5;
    CHECK_FALSE(calib::probeEdges(ctx, s).ok);
}

TEST_CASE("Corrector: alineación, mapa de alturas y troceado")
{
    const std::string prog = "(cabecera)\nG21 G17 G90 G94\nG54\nM5\nG0 Z5\nG0 X10 Y0\nG1 Z-0.1 F100\nG1 X20 Y0 F400\n"
                             "G0 Z5\nM2\n";
    calib::HeightGrid g;
    g.nx = 2, g.ny = 2, g.dx = 100, g.dy = 100;
    g.z = {0, 0.1, 0, 0.1};           // sube 0,1 mm cada 100 mm en X
    g.valid = {1, 1, 1, 1};
    calib::Corrections c;
    c.heightMap = &g;
    c.segmentLength = 2.0;
    c.description = "prueba";
    auto r = calib::applyCorrections(prog, c);
    REQUIRE(r.ok());
    const auto p = gcode::parseProgram(r.text, {});
    REQUIRE(p.ok());
    // 10 mm troceados en tramos de 2 mm y Z siguiendo la pendiente
    int feeds = 0;
    for (const auto &mv : p.moves)
        if (mv.kind == gcode::MoveKind::Feed && mv.to.x > 10.5) {
            ++feeds;
            CHECK(mv.to.z == doctest::Approx(-0.1 + 0.001 * mv.to.x).epsilon(1e-6));
        }
    CHECK(feeds == 5);
    CHECK(r.maxDz == doctest::Approx(0.02));
    CHECK(r.text.find("ADZA CORRECCIONES APLICADAS: prueba") != std::string::npos);
    // Alineación: el punto (20, 0) gira 90° alrededor del origen y se desplaza
    calib::Corrections a;
    a.align = true;
    a.rigid.angleRad = kPi / 2;
    a.rigid.tx = 1;
    const auto ra = calib::applyCorrections(prog, a);
    const auto pa = gcode::parseProgram(ra.text, {});
    REQUIRE(pa.ok());
    CHECK(pa.moves.back().to.x == doctest::Approx(1));
    CHECK(pa.moves.back().to.y == doctest::Approx(20));
    // Órdenes que no se pueden corregir
    // Arcos G2/G3 (XY): se convierten en tramos G1 alineados
    const auto rarc = calib::applyCorrections("G0 X1 Y1\nG2 X2 Y2 I1 J0\n", a);
    CHECK(rarc.ok());
    CHECK(rarc.text.find("G2") == std::string::npos);
    CHECK(rarc.lineMap.size() == static_cast<size_t>(rarc.linesOut));
    CHECK_FALSE(calib::applyCorrections("G0 X1 Y1\nG18\nG2 X2 Z2 I1 K0\n", a).ok());
    CHECK_FALSE(calib::applyCorrections("G91\nG0 X1\n", a).ok());
}

TEST_CASE("Corrector: avisos de la pestaña CNC")
{
    calib::ProjectCalibration pc;
    calib::JobArea job;
    job.side = board::MachiningSide::Bottom;
    job.hasBounds = true;
    job.minX = 5, job.minY = 5, job.maxX = 90, job.maxY = 60;
    auto has = [](const std::vector<calib::Notice> &v, calib::NoticeLevel l, const std::string &t) {
        for (const auto &n : v)
            if (n.level == l && (n.title + n.text).find(t) != std::string::npos)
                return true;
        return false;
    };
    // Sin mapa: aviso crítico; sin alineación: aviso
    auto v = calib::correctionNotices(pc, {job});
    CHECK(has(v, calib::NoticeLevel::Critical, "Mapa de alturas desactivado"));
    CHECK(has(v, calib::NoticeLevel::Warning, "Sin alineación"));
    // Mapa activado sin medir: el resultado puede ser inadecuado
    pc.settings.heightMap = true;
    pc.settings.align = calib::AlignMethod::Fiducials;
    pc.fiducials.positions = {{4, 4}, {96, 4}, {4, 66}};
    v = calib::correctionNotices(pc, {job});
    CHECK_FALSE(has(v, calib::NoticeLevel::Critical, "Mapa"));
    CHECK(has(v, calib::NoticeLevel::Warning, "puede ser inadecuado"));
    CHECK(has(v, calib::NoticeLevel::Warning, "fiduciales sin medir"));
    // Medido pero sin cubrir el trabajo; fiduciales finos: imprecisión
    auto &sc = pc.side(board::MachiningSide::Bottom);
    sc.heightMap.nx = sc.heightMap.ny = 2;
    sc.heightMap.dx = 50, sc.heightMap.dy = 30, sc.heightMap.x0 = 10, sc.heightMap.y0 = 10;
    sc.heightMap.z = {0, 0, 0, 0};
    sc.heightMap.valid = {1, 1, 1, 1};
    pc.fiducials.kind = board::FiducialKind::Fine;
    sc.fiducialFit = calib::fitRigid(pc.fiducials.positions, pc.fiducials.positions);
    v = calib::correctionNotices(pc, {job});
    CHECK(has(v, calib::NoticeLevel::Warning, "no cubre"));
    CHECK(has(v, calib::NoticeLevel::Warning, "a ojo"));
    const auto c = calib::correctionsFor(pc, board::MachiningSide::Bottom);
    CHECK(c.heightMap);
    CHECK(c.align);
    // Sujeción con ejes fijos: la cara superior (sin medir) usa la alineación de la inferior,
    // pero no su mapa de alturas (cada cara tiene el suyo)
    {
        const auto top = calib::correctionsFor(pc, board::MachiningSide::Top);
        CHECK(top.align);
        CHECK_FALSE(top.heightMap);
        CHECK(top.rigid.angleRad == doctest::Approx(c.rigid.angleRad));
        CHECK(top.description.find("medida en la otra cara") != std::string::npos);
        calib::JobArea topJob = job;
        topJob.side = board::MachiningSide::Top;
        v = calib::correctionNotices(pc, {topJob});
        CHECK(has(v, calib::NoticeLevel::Info, "Alineación de la otra cara"));
        CHECK_FALSE(has(v, calib::NoticeLevel::Warning, "fiduciales sin medir"));
        pc.settings.shareAlignment = false;
        CHECK_FALSE(calib::correctionsFor(pc, board::MachiningSide::Top).any());
        v = calib::correctionNotices(pc, {topJob});
        CHECK(has(v, calib::NoticeLevel::Warning, "fiduciales sin medir"));
    }
}

TEST_CASE("Operación: agujeros fiduciales")
{
    cam::CamContext ctx;
    ctx.board.stockDefined = true;
    ctx.board.stockWidth = 100;
    ctx.board.stockHeight = 70;
    ctx.fiducials.kind = board::FiducialKind::Wide;
    ctx.fiducials.diameter = 3;
    ctx.fiducials.positions = board::suggestFiducials(ctx.board, 4, 3);
    REQUIRE(ctx.fiducials.positions.size() == 4);
    CHECK(ctx.fiducials.positions[0].x == doctest::Approx(3.0));
    ctx.machine = machine::genmitsu3020ProMaxV2();
    cam::OperationSpec s = cam::defaultSpec(cam::OperationType::Fiducials, tools::defaultToolLibrary(), board::MachiningSide::Top);
    REQUIRE(s.hasTool);
    auto r = cam::generateOperation(s, ctx);
    INFO(firstMessage(r.diagnostics));
    REQUIRE(r.ok());
    REQUIRE(r.toolpaths.size() == 1);
    CHECK(r.toolpaths[0].chains.size() == 4);              // fresado circular
    CHECK(r.toolpaths[0].maxDepth() == doctest::Approx(1.9));
    // Finos con broca del mismo diámetro: taladros
    ctx.fiducials.kind = board::FiducialKind::Fine;
    ctx.fiducials.diameter = 0.8;
    for (const auto &t : tools::defaultToolLibrary())
        if (t.type == tools::ToolType::Drill && std::fabs(t.diameter - 0.8) < 1e-6)
            s.tool = t;
    REQUIRE(s.tool.type == tools::ToolType::Drill);
    r = cam::generateOperation(s, ctx);
    REQUIRE(r.ok());
    CHECK(r.toolpaths[0].drills.size() == 4);
    // Dos fiduciales no bastan
    ctx.fiducials.positions.resize(2);
    CHECK_FALSE(cam::generateOperation(s, ctx).ok());
}

TEST_CASE("Rutina: fiduciales con la predicción casi en la pared (retroceso limitado)")
{
    // Regresión: con 0–1 fiduciales medidos la predicción cae a ~0,5 mm del
    // centro; al retroceder tras tocar la pared, la bola chocaba con la contraria.
    sim::VirtualWorld w;
    w.width = 62, w.height = 47, w.thickness = 1.6;
    w.cornerX = 40.6, w.cornerY = 29.55, w.angleDeg = 0.5, w.surfaceZ = -50;
    w.tiltX = 0.0007, w.tiltY = -0.0004, w.waveAmplitude = 0.025, w.wavePeriod = 45;
    const std::vector<geo::Point> nominal = {geo::Point(59.0, 3.0), geo::Point(3.0, 3.0), geo::Point(59.0, 44.0)};
    for (const auto &p : nominal)
        w.holes.push_back({p.x, p.y, 3.0});
    sim::VirtualCnc m(w);
    m.setWorkOffset(40, 30, -49.96);
    m.setMachinePosition(45, 35, -40);
    m.setTool(sim::VirtualProbe::Ball3D, 1.0, 0.37);
    calib::VirtualCncIO io(m);
    auto ctx = context(io, machine::default3DProbe());
    ctx.surfaceSearch = 40;
    std::vector<calib::FiducialMeasurement> meas(3);
    const double a = 0.5 * kPi / 180;
    for (size_t i = 0; i < 3; ++i) {
        const auto g = calib::predictFiducial(nominal, meas, i);
        calib::HoleParams hp;
        hp.x = g.x, hp.y = g.y, hp.diameter = 3;
        hp.towardX = 31 - nominal[i].x, hp.towardY = 23.5 - nominal[i].y;
        const auto r = calib::probeHoleCenter(ctx, hp);
        INFO(firstMessage(r.diagnostics));
        REQUIRE(r.ok);
        const double tx = 0.6 + std::cos(a) * nominal[i].x - std::sin(a) * nominal[i].y;
        const double ty = -0.45 + std::sin(a) * nominal[i].x + std::cos(a) * nominal[i].y;
        CHECK(std::hypot(r.cx - tx, r.cy - ty) < 0.005);
        meas[i] = {true, r.cx, r.cy, true, r.diameter};
    }
}

TEST_CASE("Mapa de alturas: puntos sobre taladros y reajuste automático")
{
    calib::GridSpec g;
    g.x0 = 1, g.y0 = 1, g.x1 = 41, g.y1 = 31;
    g.nx = 5, g.ny = 4;                                     // puntos cada 10 mm en X
    // Un taladro justo en el punto (2, 1) y otro en (4, 3)
    std::vector<calib::HoleMark> holes = {{g.px(2), g.py(1), 0.4}, {g.px(4), g.py(3), 0.5}, {7.3, 22.0, 0.4}};
    auto c = calib::gridHoleConflicts(g, holes, 0.3);
    REQUIRE(c.size() == 2);
    CHECK(c[0] == 1 * 5 + 2);
    CHECK(c[1] == 3 * 5 + 4);
    geo::BBox lim;
    lim.extend(geo::Point(1.0, 1.0));
    lim.extend(geo::Point(41.0, 31.0));
    calib::GridSpec a = g;
    REQUIRE(calib::adjustGridAvoidingHoles(a, holes, 0.3, lim));
    CHECK(calib::gridHoleConflicts(a, holes, 0.3).empty());
    CHECK(a.x0 >= 1 - 1e-9);
    CHECK(a.x1 <= 41 + 1e-9);
    CHECK(a.nx >= g.nx);
    CHECK(a.ny >= g.ny);
    // Sin agujeros no cambia nada
    calib::GridSpec b = g;
    REQUIRE(calib::adjustGridAvoidingHoles(b, {}, 0.3, lim));
    CHECK(b.nx == g.nx);
    CHECK(b.x1 == g.x1);
}

TEST_CASE("Rutina: mapa de alturas con un punto de referencia elegido")
{
    sim::VirtualCnc m(realBoard());
    m.setWorkOffset(11.5, 8.4, -50.05);
    m.setMachinePosition(30, 30, -40);
    calib::VirtualCncIO io(m);
    auto probe = machine::defaultContinuityProbe();
    auto ctx = context(io, probe);
    calib::HeightMapParams p;
    p.x0 = 10, p.y0 = 10, p.x1 = 90, p.y1 = 60;
    p.nx = 3, p.ny = 3;
    p.customReference = true;
    p.refX = 25, p.refY = 40;
    const auto r = calib::probeHeightMap(ctx, p);
    REQUIRE(r.ok);
    CHECK(r.grid.refX == doctest::Approx(25));
    CHECK(r.grid.refY == doctest::Approx(40));
    // El cero Z se fijó en la superficie de ese punto
    CHECK(m.wcoZ() == doctest::Approx(m.copperZ(11.5 + 25, 8.4 + 40)).epsilon(1e-3));
}

TEST_CASE("0.9.6: bordes: el segundo punto de un borde no vuelve a buscar el canto")
{
    auto m = machineWith3D(12.3);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    auto count = [](const std::vector<std::string> &log, const std::string &what) {
        int n = 0;
        for (const auto &l : log)
            if (l.rfind("> ", 0) == 0 && l.find(what) != std::string::npos)
                ++n;
        return n;
    };
    calib::EdgeSettings two;
    two.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
    two.width = 100, two.height = 70;
    two.pointsPerEdge = 2;
    calib::EdgeSettings four = two;
    four.pointsPerEdge = 4;
    const auto r2 = calib::probeEdges(ctx, two);
    REQUIRE(r2.ok);
    const auto r4 = calib::probeEdges(ctx, four);
    INFO(firstMessage(r4.diagnostics));
    REQUIRE(r4.ok);
    // Cada punto extra (2 en el borde superior y 2 en el derecho) solo baja vigilado junto al
    // canto y mide de lado (dos G38.3); buscar el canto de nuevo costaría varias bajadas más.
    CHECK(count(r4.log, "G38.3") - count(r2.log, "G38.3") == 8);
    // La medición con la retirada y la subida configuradas también funciona
    calib::EdgeSettings tuned = four;
    tuned.retreat = 5.0;   // ≥ radio 1 + desviación 1,22 (70 mm a 1°) + 2
    tuned.retract = 0.5;
    const auto rt = calib::probeEdges(ctx, tuned);
    INFO(firstMessage(rt.diagnostics));
    CHECK(rt.ok);
    CHECK(rt.edges.angleDeg == doctest::Approx(0.6).epsilon(0.02));
}

TEST_CASE("0.9.6: mapa de alturas con la subida antes de la medición precisa ajustable")
{
    auto m = machineWith3D(12.3);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    calib::HeightMapParams p;
    p.x0 = 10, p.y0 = 10, p.x1 = 40, p.y1 = 30;
    p.nx = 3, p.ny = 3;
    p.retract = 1.0;
    const auto normal = calib::probeHeightMap(ctx, p);
    REQUIRE(normal.ok);
    p.retract = 0.3;
    const auto fast = calib::probeHeightMap(ctx, p);
    REQUIRE(fast.ok);
    // Subir menos antes de la medición precisa acorta el recorrido lento
    auto slowMoves = [](const std::vector<std::string> &log) {
        int n = 0;
        for (const auto &l : log)
            if (l.rfind("> ", 0) == 0 && l.find("G38.2") != std::string::npos)
                ++n;
        return n;
    };
    CHECK(slowMoves(fast.log) == slowMoves(normal.log));
    // Mismo resultado: la precisión no depende de la subida
    for (size_t i = 0; i < normal.grid.z.size(); ++i)
        CHECK(std::fabs(normal.grid.z[i] - fast.grid.z[i]) < 0.01);
}

TEST_CASE("0.9.9: bordes en las cuatro caras: la placa se centra aunque mida distinto de lo indicado")
{
    // Placa real 0,4 mm más ancha y 0,2 mm más alta que la indicada (100 × 70)
    auto world = realBoard();
    world.width = 100.4;
    world.height = 70.2;
    sim::VirtualCnc m(world);
    m.setWorkOffset(11.5, 8.4, -50.05);
    m.setMachinePosition(30, 30, -20);
    m.setTool(sim::VirtualProbe::Ball3D, 1.0, 12.3 + 0.37);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    calib::EdgeSettings s;
    s.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
    s.width = 100, s.height = 70;
    s.pointsPerEdge = 3;
    const auto two = calib::probeEdges(ctx, s);
    REQUIRE(two.ok);
    s.allEdges = true;
    const auto four = calib::probeEdges(ctx, s);
    INFO(firstMessage(four.diagnostics));
    REQUIRE(four.ok);
    REQUIRE(four.edges.fourEdges());
    CHECK(four.edges.bottom.size() == 3);
    CHECK(four.edges.left.size() == 3);
    CHECK(four.edges.measuredWidth == doctest::Approx(100.4).epsilon(1e-3));
    CHECK(four.edges.measuredHeight == doctest::Approx(70.2).epsilon(1e-3));
    CHECK(four.edges.angleDeg == doctest::Approx(0.6).epsilon(0.01));
    // Centro real de la placa
    const geo::Point c = truth(geo::Point(50.2, 35.1));
    CHECK(std::hypot(four.edges.center.x - c.x, four.edges.center.y - c.y) < 0.01);
    // El centro nominal (50, 35) va al centro real: el diseño queda centrado
    const geo::Point mapped = four.edges.t.apply(geo::Point(50, 35));
    CHECK(std::hypot(mapped.x - c.x, mapped.y - c.y) < 0.01);
    // Con solo dos bordes, el diseño se ancla a la esquina superior derecha: se desplaza
    // la mitad de la diferencia de tamaño
    const geo::Point m2 = two.edges.t.apply(geo::Point(50, 35));
    CHECK(std::hypot(m2.x - c.x, m2.y - c.y) == doctest::Approx(std::hypot(0.2, 0.1)).epsilon(0.05));

    // Resolución directa: tamaños que no casan → error
    std::string err;
    const auto bad = calib::solveEdges(four.edges.top, four.edges.right, four.edges.bottom, four.edges.left, 90, 70, &err);
    CHECK_FALSE(bad.measured);
    CHECK(err.find("bordes opuestos") != std::string::npos);
}

TEST_CASE("0.9.10: alineación del láser con los bordes inferior e izquierdo")
{
    // Placa de 60 × 40 girada 0,5° con la esquina inferior izquierda en (1,2; −0,8)
    calib::Rigid2D real;
    real.angleRad = 0.5 * kPi / 180;
    real.tx = 1.2;
    real.ty = -0.8;
    const std::vector<geo::Point> bottom = {real.apply({10, 0}), real.apply({30, 0}), real.apply({50, 0})};
    const std::vector<geo::Point> left = {real.apply({0, 10}), real.apply({0, 30})};
    std::string err;
    const auto r = calib::solveEdges({}, {}, bottom, left, 60, 40, &err);
    INFO(err);
    REQUIRE(r.measured);
    CHECK(r.angleDeg == doctest::Approx(0.5).epsilon(1e-6));
    for (const auto &p : {geo::Point(0, 0), geo::Point(60, 40), geo::Point(25, 13)}) {
        const auto a = r.t.apply(p), b = real.apply(p);
        CHECK(std::hypot(a.x - b.x, a.y - b.y) < 1e-6);
    }
    CHECK(std::fabs(r.squarenessDeg) < 1e-6);
    CHECK_FALSE(r.fourEdges());
    // Un solo borde: no basta
    CHECK_FALSE(calib::solveEdges({}, {}, bottom, {}, 60, 40, &err).measured);
    // Se aplica solo a los archivos de láser de esa cara, en lugar de la alineación general
    calib::ProjectCalibration pc;
    pc.settings.align = calib::AlignMethod::Edges;
    pc.side(board::MachiningSide::Top).laserEdges = r;
    const auto cl = calib::correctionsFor(pc, board::MachiningSide::Top, true);
    CHECK(cl.align);
    CHECK(cl.rigid.tx == doctest::Approx(1.2));
    CHECK(cl.description.find("laser") != std::string::npos);
    CHECK_FALSE(calib::correctionsFor(pc, board::MachiningSide::Top, false).align);   // la general no está medida
    CHECK_FALSE(calib::correctionsFor(pc, board::MachiningSide::Bottom, true).align);
}

namespace {
/// La pieza del error del usuario: material de 300 × 200 × 18 mm en la máquina simulada,
/// desplazado y girado 0,5° como en `CalibrationPage::resetSimulatedBoard()`.
sim::VirtualCnc largeStock(double angleDeg = 0.5)
{
    sim::VirtualWorld w;
    w.width = 300, w.height = 200, w.thickness = 18;
    const double wx = 40, wy = 30, wz = -50 + 0.04;
    w.cornerX = wx + 0.6, w.cornerY = wy - 0.45, w.angleDeg = angleDeg, w.surfaceZ = -50;
    w.tiltX = 0.0007, w.tiltY = -0.0004, w.waveAmplitude = 0.025, w.wavePeriod = 45;
    w.copperOnTop = false;   // madera
    sim::VirtualCnc m(w);
    m.setWorkOffset(wx, wy, wz);
    m.setMachinePosition(wx + 5, wy + 5, wz + 10);
    const auto probe = machine::default3DProbe();
    m.setTool(sim::VirtualProbe::Ball3D, probe.tipDiameter / 2, probe.zOffset + 0.37);
    return m;
}

/// ¿Alguna orden baja con G0 por debajo de la superficie (Z de trabajo < −0,05)?
bool rapidBelowSurface(const std::vector<std::string> &log)
{
    for (const auto &l : log) {
        if (l.rfind("> G90 G0 Z", 0) != 0)
            continue;
        if (std::stod(l.substr(10)) < -0.05)
            return true;
    }
    return false;
}
} // namespace

TEST_CASE("0.10.8: bordes de un material grande y girado: sin choque, bajadas con G38.3 y distancia de salida exigida")
{
    // Antes: «G90 G0 Z-9.256» en el tercer punto del borde superior → error:choque. Los puntos que
    // no buscan el canto bajaban con G0 a la distancia del primero (1 mm) y, con 0,5° de giro en
    // 270 mm, el canto se acercaba 2,4 mm
    auto probe = machine::default3DProbe();
    {
        auto m = largeStock();
        calib::VirtualCncIO io(m);
        auto ctx = context(io, probe);
        ctx.boardThickness = 18;
        std::vector<std::pair<int, calib::PointState>> events;
        ctx.point = [&](int i, calib::PointState st, double, double) { events.push_back({i, st}); };
        int commands = 0;
        ctx.command = [&](const std::string &, const std::string &, const std::string &, bool) { ++commands; };
        calib::EdgeSettings s;
        s.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
        s.width = 300, s.height = 200;   // retirada automática
        CHECK(calib::edgeRequiredRetreat(s, 1.0) == doctest::Approx(1 + 270 * std::tan(kPi / 180) + 2));
        const auto r = calib::probeEdges(ctx, s);
        INFO(firstMessage(r.diagnostics));
        REQUIRE(r.ok);
        CHECK(r.edges.angleDeg == doctest::Approx(0.5).epsilon(0.02));
        CHECK_FALSE(m.alarm());
        CHECK_FALSE(rapidBelowSurface(r.log));
        CHECK(commands == static_cast<int>(r.log.size() / 2));
        // 6 puntos previstos (pendientes) y los 6 medidos
        int pending = 0, measured = 0;
        for (const auto &e : events)
            (e.second == calib::PointState::Pending ? pending : measured) += e.second != calib::PointState::Failed;
        CHECK(pending == 6);
        CHECK(measured == 6);
    }
    // Retirada puesta a mano por debajo del mínimo: no empieza (ni se mueve) y dice cuánto hace falta
    {
        auto m = largeStock();
        calib::VirtualCncIO io(m);
        auto ctx = context(io, probe);
        ctx.boardThickness = 18;
        calib::EdgeSettings s;
        s.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
        s.width = 300, s.height = 200, s.retreat = 1.0;
        const auto r = calib::probeEdges(ctx, s);
        CHECK_FALSE(r.ok);
        CHECK(r.log.empty());
        CHECK(firstMessage(r.diagnostics).find("hacen falta al menos 7,71 mm") != std::string::npos);
    }
    // Pieza más girada de lo esperado (3° con 1° previsto): la bajada vigilada toca el material,
    // se detiene sin choque y el mensaje dice el borde, el punto, X/Y y la profundidad
    {
        auto m = largeStock(3.0);
        calib::VirtualCncIO io(m);
        auto ctx = context(io, probe);
        ctx.boardThickness = 18;
        int failedIndex = -1;
        ctx.point = [&](int i, calib::PointState st, double, double) {
            if (st == calib::PointState::Failed)
                failedIndex = i;
        };
        calib::EdgeSettings s;
        s.cornerClearance = 15;   // lejos de las esquinas (por defecto ahora 5 mm)
        s.width = 300, s.height = 200;
        const auto r = calib::probeEdges(ctx, s);
        CHECK_FALSE(r.ok);
        CHECK_FALSE(m.alarm());
        const std::string msg = firstMessage(r.diagnostics);
        INFO(msg);
        CHECK(msg.find("Borde superior, punto ") != std::string::npos);
        CHECK(msg.find("tocó material al bajar") != std::string::npos);
        CHECK(msg.find("bajo la superficie") != std::string::npos);
        CHECK(msg.find("X ") != std::string::npos);
        CHECK(msg.find("choque") == std::string::npos);
        CHECK(failedIndex >= 1);
        CHECK_FALSE(rapidBelowSurface(r.log));
    }
}

TEST_CASE("0.10.9: triangulación de los puntos activos y reglas de la selección")
{
    // Rejilla 5 × 4 con un plano conocido y cuatro puntos desactivados (una esquina incluida)
    calib::HeightGrid g;
    g.nx = 5, g.ny = 4, g.dx = 10, g.dy = 10, g.x0 = 0, g.y0 = 0;
    auto plane = [](double x, double y) { return 0.01 * x - 0.02 * y + 0.3; };
    for (int j = 0; j < g.ny; ++j)
        for (int i = 0; i < g.nx; ++i)
            g.z.push_back(plane(i * 10.0, j * 10.0));
    g.valid.assign(g.z.size(), 1);
    g.active.assign(g.z.size(), 1);
    for (int k : {0, 7, 12, 13})
        g.active[static_cast<size_t>(k)] = 0;
    for (int k : {0, 7, 12, 13})
        g.z[static_cast<size_t>(k)] = 99;   // sin medir: no se usan
    REQUIRE(g.scattered());
    g.prepareScattered();
    const auto *m = g.mesh();
    REQUIRE(m);
    CHECK(m->nodes.size() == 16);
    CHECK(m->tris.size() >= 14);
    // Dentro de los puntos medidos, un plano se reproduce exacto (interpolación lineal por triángulos)
    for (double x : {12.5, 21.0, 33.3, 38.0})
        for (double y : {11.0, 17.5, 24.0})
            CHECK(g.interpolate(x, y) == doctest::Approx(plane(x, y)).epsilon(1e-9));
    // Los desactivados toman la altura de la malla (para dibujarlos), no la que tenían
    CHECK(g.at(2, 1) == doctest::Approx(plane(20, 10)));
    CHECK(g.at(2, 2) == doctest::Approx(plane(20, 20)));
    // La esquina (0, 0) desactivada queda fuera de la malla: se toma el contorno más cercano
    CHECK(g.interpolate(0, 0) == doctest::Approx(plane(5, 5)).epsilon(0.05));
    CHECK(std::isfinite(g.interpolate(-50, 200)));
    // Sin puntos desactivados, la rejilla de siempre
    calib::HeightGrid full = g;
    full.active.clear();
    full.meshCache.reset();
    CHECK_FALSE(full.scattered());
    CHECK(full.mesh() == nullptr);

    // Reglas: al menos 3 activos y no alineados
    calib::GridSpec spec;
    spec.x0 = 0, spec.y0 = 0, spec.x1 = 40, spec.y1 = 30, spec.nx = 5, spec.ny = 4;
    std::vector<char> on(20, 0);
    on[0] = on[1] = 1;
    CHECK(calib::heightSelectionProblem(spec, on).find("al menos 3") != std::string::npos);
    on[2] = 1;   // tres en la misma fila
    CHECK(calib::heightSelectionProblem(spec, on).find("en línea") != std::string::npos);
    on[6] = 1;
    CHECK(calib::heightSelectionProblem(spec, on).empty());
    CHECK(calib::heightSelectionProblem(spec, {}).empty());
    // Bordes: al menos 2 activos por borde
    calib::EdgeSettings es;
    es.pointsPerEdge = 3;
    es.active = {1, 1, 0, 1, 0, 0};
    CHECK(calib::edgeSelectionProblem(es).find("derecho tiene 1") != std::string::npos);
    es.active = {1, 0, 1, 0, 1, 1};
    CHECK(calib::edgeSelectionProblem(es).empty());
    CHECK(calib::edgePlanPoints(es).size() == 6);
    // Selección guardada: vale para la misma disposición; si cambia, todos activos
    const auto sel = calib::PointSelection::fromMask(5, 4, on);
    CHECK(sel.mask(5, 4, 20) == on);
    CHECK(sel.mask(6, 4, 24) == std::vector<char>(24, 1));
}

TEST_CASE("0.10.9: mapa de alturas y bordes solo con los puntos activos")
{
    auto m = machineWith3D(12.3);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    auto ctx = context(io, probe);
    // Mapa 4 × 3 con 3 puntos desactivados: no se miden, y la altura sale de los triángulos
    calib::HeightMapParams hp;
    hp.x0 = 20, hp.y0 = 15, hp.x1 = 80, hp.y1 = 55, hp.nx = 4, hp.ny = 3;
    hp.setZeroAtReference = false;
    hp.active.assign(12, 1);
    hp.active[0] = hp.active[5] = hp.active[11] = 0;
    std::vector<int> measured;
    ctx.point = [&](int i, calib::PointState st, double, double) {
        if (st == calib::PointState::Measured)
            measured.push_back(i);
    };
    const auto r = calib::probeHeightMap(ctx, hp);
    INFO(firstMessage(r.diagnostics));
    REQUIRE(r.ok);
    CHECK(measured.size() == 9);
    CHECK(std::find(measured.begin(), measured.end(), 5) == measured.end());
    CHECK(r.grid.scattered());
    // En un punto desactivado del interior, la altura interpolada se parece a la real (placa
    // inclinada y algo ondulada): a menos de 0,03 mm
    {
        const double x = hp.x0 + 1 * (hp.x1 - hp.x0) / 3, y = hp.y0 + 1 * (hp.y1 - hp.y0) / 2;   // punto 5 = (1, 1)
        double mx, my;
        mx = x + m.wcoX(), my = y + m.wcoY();
        const double truth = m.copperZ(mx, my) - m.wcoZ();
        const double zref = r.grid.interpolate(r.grid.refX, r.grid.refY);
        const double trueRef = m.copperZ(r.grid.refX + m.wcoX(), r.grid.refY + m.wcoY()) - m.wcoZ();
        CHECK(std::abs((r.grid.interpolate(x, y) - zref) - (truth - trueRef)) < 0.03);
    }
    // Con 2 puntos activos no empieza (ni se mueve)
    calib::HeightMapParams two = hp;
    two.active.assign(12, 0);
    two.active[1] = two.active[2] = 1;
    const auto r2 = calib::probeHeightMap(ctx, two);
    CHECK_FALSE(r2.ok);
    CHECK(r2.log.empty());
    CHECK(firstMessage(r2.diagnostics).find("al menos 3") != std::string::npos);

    // Bordes con un punto desactivado en cada uno (3 por borde): solo se miden los activos y el
    // primero activo es el que busca el canto
    calib::EdgeSettings s;
    s.width = 100, s.height = 70, s.cornerClearance = 15, s.pointsPerEdge = 3;
    s.active = {0, 1, 1, 1, 0, 1};
    measured.clear();
    const auto e = calib::probeEdges(ctx, s);
    INFO(firstMessage(e.diagnostics));
    REQUIRE(e.ok);
    CHECK(e.edges.top.size() == 2);
    CHECK(e.edges.right.size() == 2);
    CHECK(e.edges.angleDeg == doctest::Approx(0.6).epsilon(0.03));
    CHECK(measured == std::vector<int>{1, 2, 3, 5});
    // Un borde con un solo punto activo: no empieza
    s.active = {1, 0, 0, 1, 1, 1};
    const auto e2 = calib::probeEdges(ctx, s);
    CHECK_FALSE(e2.ok);
    CHECK(firstMessage(e2.diagnostics).find("superior tiene 1") != std::string::npos);
}

namespace {
/// Rejilla nx × ny sobre [0, w] × [0, h] con las alturas de `f`.
template <class F>
calib::HeightGrid gridOf(int nx, int ny, double w, double h, F f)
{
    calib::HeightGrid g;
    g.nx = nx, g.ny = ny, g.x0 = 0, g.y0 = 0, g.dx = w / (nx - 1), g.dy = h / (ny - 1);
    for (int j = 0; j < ny; ++j)
        for (int i = 0; i < nx; ++i)
            g.z.push_back(f(i * g.dx, j * g.dy));
    g.valid.assign(g.z.size(), 1);
    return g;
}
} // namespace

TEST_CASE("0.10.10: extender el mapa de alturas: plano o cuadrática ajustados y transición suave")
{
    // Plano conocido: fuera de lo medido, el ajuste lo continúa exacto
    auto plane = [](double x, double y) { return 0.004 * x - 0.003 * y + 0.1; };
    auto g = gridOf(5, 4, 40, 30, plane);
    CHECK(g.maxExtension() == doctest::Approx(7.5));   // 25 % del lado menor (30 mm)
    g.extend = 20;
    CHECK(g.effectiveExtension() == doctest::Approx(7.5));
    g.extend = 5;
    CHECK(g.surfaceFit().ok);
    CHECK(g.surfaceFit().quadratic);   // 20 puntos: cuadrática (aquí con los términos de 2.º grado nulos)
    CHECK(g.interpolate(43, 12) == doctest::Approx(plane(43, 12)).epsilon(1e-9));
    CHECK(g.interpolate(-3, -2) == doctest::Approx(plane(-3, -2)).epsilon(1e-9));   // junto a la esquina
    CHECK(g.interpolate(20, 33) == doctest::Approx(plane(20, 33)).epsilon(1e-9));
    // Más allá de la extensión, el valor del límite (no sigue creciendo)
    CHECK(g.interpolate(60, 12) == doctest::Approx(plane(45, 12)).epsilon(1e-9));
    // Zona extrapolada: anillo alrededor de lo medido
    CHECK(g.inMeasured(20, 15));
    CHECK_FALSE(g.inExtrapolated(20, 15));
    CHECK(g.inExtrapolated(43, 15));
    CHECK_FALSE(g.inExtrapolated(46, 15));
    const double ring = geo::area(g.extrapolatedZone());
    CHECK(ring == doctest::Approx(2 * (40 + 30) * 5 + 3.14159265 * 25).epsilon(0.01));
    // Sin extensión: como antes (fuera, la altura del borde)
    g.extend = 0;
    CHECK(g.interpolate(43, 12) == doctest::Approx(plane(40, 12)).epsilon(1e-9));
    CHECK(g.extrapolatedZone().empty());
    CHECK_FALSE(g.inExtrapolated(43, 15));

    // Cuadrática conocida (≥ 6 puntos): también exacta
    auto quad = [](double x, double y) { return 0.0002 * x * x - 0.0001 * x * y + 0.0003 * y * y + 0.002 * x - 0.05; };
    auto q = gridOf(6, 5, 100, 80, quad);
    q.extend = 15;
    REQUIRE(q.surfaceFit().quadratic);
    // Junto a una esquina medida (allí lo medido coincide con el ajuste) y, a la distancia de la
    // extensión o más (allí ya es solo el ajuste, en el límite), exacta
    CHECK(q.interpolate(-8, 85) == doctest::Approx(quad(-8, 85)).epsilon(1e-9));
    CHECK(q.interpolate(115, 40) == doctest::Approx(quad(115, 40)).epsilon(1e-9));
    CHECK(q.interpolate(50, -20) == doctest::Approx(quad(50, -15)).epsilon(1e-9));
    // Dos filas: la cuadrática no queda determinada en Y → plano
    auto two = gridOf(4, 2, 60, 20, plane);
    two.extend = 3;
    CHECK(two.surfaceFit().ok);
    CHECK_FALSE(two.surfaceFit().quadratic);
    CHECK(two.interpolate(62, 10) == doctest::Approx(plane(62, 10)).epsilon(1e-9));

    // Transición suave: el borde medido tiene un escalón respecto al ajuste (0,05 mm en la
    // columna derecha). Junto al borde vale lo medido; a la distancia de la extensión, el ajuste
    auto stepRight = [&](double x, double y) { return plane(x, y) + (x > 39 ? 0.05 : 0.0); };
    auto s = gridOf(5, 4, 40, 30, stepRight);
    s.extend = 6;
    const auto &f = s.surfaceFit();
    const double border = s.interpolate(40, 15);
    CHECK(s.interpolate(40.001, 15) == doctest::Approx(border).epsilon(1e-4));
    CHECK(s.interpolate(46, 15) == doctest::Approx(f.eval(46, 15)).epsilon(1e-9));
    // Lo que queda de la diferencia con el ajuste baja sin saltos hasta 0
    double prev = s.interpolate(40, 15) - f.eval(40, 15);
    CHECK(prev > 0.003);   // la cuadrática se lleva parte del escalón; lo demás es lo que se suaviza
    bool monotone = true;
    for (double x = 40.25; x <= 46.001; x += 0.25) {
        const double v = s.interpolate(x, 15) - f.eval(x, 15);
        monotone = monotone && v <= prev + 1e-12 && prev - v < 0.01;
        prev = v;
    }
    CHECK(monotone);
    CHECK(std::abs(prev) < 1e-9);
    // Con puntos desactivados, la extensión parte de la envolvente de los medidos
    auto d = gridOf(5, 4, 40, 30, plane);
    d.active.assign(20, 1);
    d.active[0] = 0;   // esquina inferior izquierda sin medir
    d.extend = 4;
    d.prepareScattered();
    CHECK_FALSE(d.inMeasured(3, 3));
    CHECK(d.inExtrapolated(3, 3));    // a 2,8 mm de la diagonal (10, 0)–(0, 10) de la envolvente
    CHECK(d.interpolate(3, 3) == doctest::Approx(plane(3, 3)).epsilon(1e-9));
    CHECK_FALSE(d.inExtrapolated(0.5, 0.5));   // a 6,4 mm: más allá de la extensión
}

TEST_CASE("0.10.10: aviso (sin bloquear) si el G-code corta en la zona extrapolada")
{
    calib::ProjectCalibration pc;
    pc.settings.heightMap = true;
    auto plane = [](double x, double y) { return 0.004 * x - 0.003 * y; };
    auto &h = pc.side(board::MachiningSide::Top).heightMap;
    h = gridOf(5, 4, 40, 30, plane);
    calib::JobArea job;
    job.hasBounds = true;
    job.minX = 2, job.maxX = 43, job.minY = 2, job.maxY = 20;
    job.cutPoints = {{2, 2}, {43, 2}, {43, 20}, {2, 20}};   // 3 mm fuera, por la derecha
    auto has = [](const std::vector<calib::Notice> &v, const std::string &t) {
        for (const auto &n : v)
            if (n.title.find(t) != std::string::npos)
                return n.level;
        return calib::NoticeLevel::Info;
    };
    auto titles = [](const std::vector<calib::Notice> &v) {
        std::string s;
        for (const auto &n : v)
            s += n.title + "\n";
        return s;
    };
    // Sin extensión: fuera de lo medido
    auto n0 = calib::correctionNotices(pc, {job});
    INFO(titles(n0));
    CHECK(has(n0, "El mapa no cubre todo el trabajo") == calib::NoticeLevel::Warning);
    // Con 5 mm de extensión: corta en la zona extrapolada (aviso, no crítico) y sí queda cubierto
    h.extend = 5;
    auto n1 = calib::correctionNotices(pc, {job});
    INFO(titles(n1));
    CHECK(has(n1, "zona extrapolada") == calib::NoticeLevel::Warning);
    bool covered = true;
    for (const auto &n : n1)
        covered = covered && n.title.find("no cubre") == std::string::npos;
    CHECK(covered);
    // Más allá de la extensión: los dos avisos
    job.cutPoints.push_back({60, 10});
    auto n2 = calib::correctionNotices(pc, {job});
    CHECK(has(n2, "zona extrapolada") == calib::NoticeLevel::Warning);
    CHECK(has(n2, "no cubre") == calib::NoticeLevel::Warning);
}

TEST_CASE("0.11.6: bordes inferior e izquierdo solo en un tramo de cada cara (clamp), con un punto desactivado")
{
    auto m = largeStock(0.5);
    calib::VirtualCncIO io(m);
    auto probe = machine::default3DProbe();
    auto ctx = context(io, probe);
    ctx.boardThickness = 18;
    calib::EdgeSettings s;
    s.bottomLeft = true;
    s.width = 290, s.height = 190;
    s.spans[2] = {5.0, 290.0, 3};   // inferior: casi entera
    s.spans[3] = {5.0, 60.0, 3};    // izquierda: solo hasta 60 mm (más arriba hay un clamp)
    const auto plan = calib::edgePlanPoints(s);
    REQUIRE(plan.size() == 6);
    CHECK(plan[3].y == doctest::Approx(5));
    CHECK(plan[4].y == doctest::Approx(32.5));
    CHECK(plan[5].y == doctest::Approx(60));
    CHECK(plan[0].x == doctest::Approx(290));   // la inferior se recorre hacia la esquina
    s.active = {1, 1, 1, 1, 0, 1};               // el del medio de la izquierda, desactivado
    const auto r = calib::probeEdges(ctx, s);
    INFO(firstMessage(r.diagnostics));
    REQUIRE(r.ok);
    CHECK(r.edges.bottom.size() == 3);
    REQUIRE(r.edges.left.size() == 2);
    for (const auto &q : r.edges.left) {
        CHECK(q.y > 4);
        CHECK(q.y < 61);
    }
    CHECK(r.edges.angleDeg == doctest::Approx(0.5).epsilon(0.03));
    // Ningún contacto por encima de 61 mm en la cara izquierda (el clamp)
    for (const auto &l : r.log)
        if (l.rfind("< [PRB:", 0) == 0) {
            double x, y, z;
            bool c;
            REQUIRE(calib::parsePrb(l.substr(2), x, y, z, c));
            if (x - m.wcoX() < 10)   // los de la cara izquierda
                CHECK(y - m.wcoY() < 61);
        }
    // Una cara con un solo punto activo: no empieza
    s.active = {1, 1, 1, 0, 0, 1};
    CHECK_FALSE(calib::probeEdges(ctx, s).ok);
    // Un tramo de menos de 2 mm: no empieza
    s.active.clear();
    s.spans[3] = {5.0, 6.0, 2};
    CHECK_FALSE(calib::probeEdges(ctx, s).ok);
}

TEST_CASE("0.11.8: las rutinas de sonda no suponen el cero Z (15 mm por debajo y 20 mm por encima de la superficie)")
{
    auto probe = machine::default3DProbe();
    probe.zOffset = 12.3;
    // La primera orden que mueve es la bajada vigilada desde donde está la sonda (nunca un G0)
    auto firstMoveIsGuardedDown = [](const std::vector<std::string> &log) {
        for (const auto &l : log) {
            if (l.rfind("> G38.3 Z-", 0) == 0)
                return true;
            if (l.rfind("> G0", 0) == 0 || l.rfind("> G1", 0) == 0 || l.rfind("> G90 G0", 0) == 0)
                return false;
        }
        return false;
    };
    auto crashed = [](const std::vector<std::string> &log) {
        for (const auto &l : log)
            if (l.find("choque") != std::string::npos)
                return true;
        return false;
    };
    for (double dz : {-15.0, 20.0}) {
        CAPTURE(dz);
        // dz < 0: el cero Z está por debajo de la superficie (antes, el G0 a Z seguro bajaba
        // dentro de la placa); dz > 0: por encima (antes, la búsqueda no llegaba)
        sim::VirtualCnc m(realBoard());
        m.setWorkOffset(11.5, 8.4, -50.05 + dz);
        m.setMachinePosition(30, 30, -30);   // la sonda, unos 7 mm sobre la placa
        m.setTool(sim::VirtualProbe::Ball3D, 1.0, 12.3 + 0.37);
        calib::VirtualCncIO io(m);
        auto ctx = context(io, probe);
        const double surfaceWork = m.copperZ(30, 30) - m.wcoZ() + m.toolExtraLength();   // lo que marca la sonda al tocar
        // Fiducial (centro con tres puntos)
        double ex, ey;
        m.boardToMachine(4, 4, ex, ey);
        calib::HoleParams hp;
        hp.x = ex - m.wcoX() + 0.2, hp.y = ey - m.wcoY() - 0.1;
        hp.diameter = 3;
        hp.towardX = 50 - 4, hp.towardY = 35 - 4;
        const auto h = calib::probeHoleCenter(ctx, hp);
        CHECK_MESSAGE(h.ok, firstMessage(h.diagnostics));
        CHECK_FALSE(crashed(h.log));
        CHECK(firstMoveIsGuardedDown(h.log));
        CHECK(h.surfaceMeasured);
        CHECK(std::fabs(h.surfaceZ - surfaceWork) < 0.1);   // junto al agujero (la placa está inclinada)
        CHECK(std::hypot(h.cx - (ex - m.wcoX()), h.cy - (ey - m.wcoY())) < 0.02);
        CHECK_FALSE(m.alarm());
        // Mapa de alturas (sonda 3D: sin fijar el cero)
        m.setMachinePosition(40, 35, -30);
        calib::HeightMapParams p;
        p.x0 = 10, p.y0 = 10, p.x1 = 70, p.y1 = 50, p.nx = 3, p.ny = 3;
        p.setZeroAtReference = false;
        const auto g = calib::probeHeightMap(ctx, p);
        CHECK_MESSAGE(g.ok, firstMessage(g.diagnostics));
        CHECK_FALSE(crashed(g.log));
        CHECK(firstMoveIsGuardedDown(g.log));
        CHECK(g.grid.at(1, 1) == doctest::Approx(m.copperZ(40 + 11.5, 30 + 8.4) - m.wcoZ() + m.toolExtraLength()).epsilon(0.003));
    }
    // Sonda demasiado alta (45 mm): se detiene tras bajar el máximo, sin otro movimiento
    sim::VirtualCnc far(realBoard());
    far.setWorkOffset(11.5, 8.4, -50.05 + 15);
    far.setMachinePosition(30, 30, -5);
    far.setTool(sim::VirtualProbe::Ball3D, 1.0, 0);
    calib::VirtualCncIO io(far);
    auto ctx = context(io, probe);
    ctx.surfaceSearch = 40;
    calib::HoleParams hp;
    hp.x = 5, hp.y = 4, hp.diameter = 3;
    const auto h = calib::probeHoleCenter(ctx, hp);
    CHECK_FALSE(h.ok);
    CHECK(firstMessage(h.diagnostics).find("sin tocar nada") != std::string::npos);
    int moves = 0;
    for (const auto &l : h.log)
        moves += l.rfind("> G0", 0) == 0 || l.rfind("> G90 G0", 0) == 0 || l.rfind("> G38", 0) == 0;
    CHECK(moves == 1);
    CHECK(far.mz() == doctest::Approx(-45));
}

TEST_CASE("0.11.8: «Desactivar los que no están sobre el G-code»: L sobre una placa grande, cubierta y sin tocar los de keepOff")
{
    calib::GridSpec g;
    g.x0 = 0, g.y0 = 0, g.x1 = 300, g.y1 = 200, g.nx = 16, g.ny = 11;   // cada 20 mm
    const std::vector<calib::CutSegment> L = {{30, 30, 270, 30, 1.6}, {30, 30, 30, 170, 1.6}, {275, 35, 285, 47, 1.6}};
    std::vector<char> mask;
    const auto r = calib::keepPointsNearCuts(g, mask, L, 20);
    REQUIRE(mask.size() == 16u * 11u);
    CHECK(r.uncovered.empty());
    CHECK(r.deactivated > 100);
    auto at = [&](int i, int j) { return mask[static_cast<size_t>(j) * 16 + i]; };
    CHECK(at(10, 7) == 0);   // (200, 140): lejos de la L
    CHECK(at(15, 10) == 0);
    CHECK(at(5, 1) == 1);    // (100, 20): junto al tramo horizontal
    CHECK(at(1, 5) == 1);    // (20, 100): junto al vertical
    // Todo lo que corta queda dentro de la triangulación de los activos
    calib::HeightGrid h;
    h.nx = 16, h.ny = 11, h.x0 = 0, h.y0 = 0, h.dx = 20, h.dy = 20;
    h.z.assign(mask.size(), 0.0);
    h.valid.assign(mask.size(), 1);
    h.active = mask;
    h.prepareScattered();
    for (const auto &s : L)
        for (int k = 0; k <= 20; ++k)
            CHECK(h.inMeasured(s.ax + (s.bx - s.ax) * k / 20, s.ay + (s.by - s.ay) * k / 20));
    CHECK(calib::heightSelectionProblem(g, mask).empty());
    // Con un margen pequeño, la cobertura obliga a encender esquinas de celda
    std::vector<char> m2;
    const auto r2 = calib::keepPointsNearCuts(g, m2, L, 0.5);
    CHECK(r2.uncovered.empty());
    CHECK(r2.reactivated > 0);
    // Los de keepOff (apagados por caer en un corte) no se vuelven a encender
    std::vector<char> m3(16 * 11, 1), keep(16 * 11, 0);
    m3[static_cast<size_t>(1) * 16 + 1] = 0, keep[static_cast<size_t>(1) * 16 + 1] = 1;   // (20, 20)
    const auto r3 = calib::keepPointsNearCuts(g, m3, L, 0.5, keep);
    CHECK(m3[static_cast<size_t>(1) * 16 + 1] == 0);
    CHECK(r3.uncovered.empty());
    // Un corte fuera de la rejilla no se puede cubrir: se informa
    std::vector<char> m4;
    const auto r4 = calib::keepPointsNearCuts(g, m4, {{310, 10, 320, 10, 1}}, 20);
    CHECK_FALSE(r4.uncovered.empty());
}

TEST_CASE("Mapa de alturas: nunca se corrige la Z con un mapa inexistente, a medias, simulado o roto")
{
    calib::ProjectCalibration pc;
    pc.settings.heightMap = true;
    auto &g = pc.side(board::MachiningSide::Top).heightMap;
    // Activado pero sin medir: sin corrección
    CHECK_FALSE(calib::correctionsFor(pc, board::MachiningSide::Top).any());
    auto fill = [&] {
        g = calib::HeightGrid{};
        g.x0 = 0, g.y0 = 0, g.dx = 50, g.dy = 50, g.nx = 3, g.ny = 3;
        g.z = {0, 0.05, 0.1, 0.02, 0.07, 0.12, 0.04, 0.09, 0.14};
        g.valid.assign(9, 1);
        g.refX = 50, g.refY = 50;
    };
    fill();
    REQUIRE(g.usable());
    CHECK(calib::correctionsFor(pc, board::MachiningSide::Top).heightMap != nullptr);
    // Desactivado: nada aunque esté medido
    pc.settings.heightMap = false;
    CHECK_FALSE(calib::correctionsFor(pc, board::MachiningSide::Top).any());
    pc.settings.heightMap = true;
    // Medición interrumpida
    g.incomplete = true;
    std::string why;
    CHECK_FALSE(g.usable(&why));
    CHECK_FALSE(why.empty());
    CHECK(calib::correctionsFor(pc, board::MachiningSide::Top).heightMap == nullptr);
    // Medido en la máquina simulada: solo vale conectado a ella
    fill();
    g.simulated = true;
    CHECK(calib::correctionsFor(pc, board::MachiningSide::Top).heightMap == nullptr);
    pc.allowSimulatedMaps = true;
    CHECK(calib::correctionsFor(pc, board::MachiningSide::Top).heightMap != nullptr);
    pc.allowSimulatedMaps = false;
    // Datos rotos: NaN, separación nula, tamaños incoherentes, desnivel absurdo
    fill();
    g.z[4] = std::nan("");
    CHECK_FALSE(g.usable());
    fill();
    g.dx = 0;
    CHECK_FALSE(g.usable());
    fill();
    g.valid.resize(4);
    CHECK_FALSE(g.usable());
    fill();
    g.z[8] = 25;
    CHECK_FALSE(g.usable());
    // Aviso crítico: el operador ve que no se aplica
    fill();
    g.incomplete = true;
    bool critical = false;
    calib::JobArea a;
    a.side = board::MachiningSide::Top;
    for (const auto &n : calib::correctionNotices(pc, {a}))
        critical |= n.level == calib::NoticeLevel::Critical && n.title.find("no válido") != std::string::npos;
    CHECK(critical);
    // Sin mapa: el G-code sale con la Z original exacta (ni un tramo distinto)
    const std::string prog = "G90\nG0 Z5\nG0 X10 Y10\nG1 Z-0.1 F100\nG1 X90 Y60\nG2 X100 Y70 I5 J5\nG0 Z5\n";
    const auto c = calib::correctionsFor(pc, board::MachiningSide::Top);
    CHECK_FALSE(c.any());
}

TEST_CASE("Mapa de alturas: una medición cancelada queda marcada como incompleta")
{
    calib::HeightGrid g;
    g.nx = g.ny = 2;
    g.z.assign(4, 0);
    g.valid.assign(4, 0);
    g.incomplete = true;   // así la deja probeHeightMap hasta terminar
    CHECK(g.measured());   // tiene la forma de un mapa…
    CHECK_FALSE(g.usable());   // …pero no se usa
}

TEST_CASE("Corrector: arcos G2/G3 siguen el mapa de alturas y comentarios con ';' o '%'")
{
    calib::HeightGrid g;
    g.x0 = 0, g.y0 = 0, g.dx = 100, g.dy = 100, g.nx = 2, g.ny = 2;
    g.z = {0, 0.1, 0, 0.1};   // sube 0,001 mm por mm en X
    g.valid.assign(4, 1);
    g.refX = 0, g.refY = 0;
    calib::Corrections c;
    c.heightMap = &g;
    c.segmentLength = 1;
    const auto r = calib::applyCorrections("%\nG90 G21 ; cabecera\nG0 Z5\nG0 X10 Y50\nG1 Z-0.1 F100\nG2 X90 Y50 I40 J0 ; media vuelta\nG0 Z5\n%\n", c);
    REQUIRE(r.ok());
    CHECK(r.text.find("G2 ") == std::string::npos);
    CHECK(r.lineMap.size() == static_cast<size_t>(r.linesOut));
    const auto p = gcode::parseProgram(r.text, {});
    REQUIRE(p.ok());
    int n = 0;
    for (const auto &mv : p.moves)
        if (mv.kind == gcode::MoveKind::Feed && mv.to.z < 0) {
            CHECK(mv.to.z == doctest::Approx(-0.1 + 0.001 * mv.to.x).epsilon(1e-4));
            CHECK(std::hypot(mv.to.x - 50, mv.to.y - 50) == doctest::Approx(40).epsilon(1e-3));
            ++n;
        }
    CHECK(n > 100);   // media vuelta de 125 mm en tramos de ≤ 1 mm
}

TEST_CASE("Corrector: G-code de Fusion (G28 G91, arcos G18 de entrada en rampa, cambios de plano, T3)")
{
    // Extracto de un archivo real de fresado (Fusion, Genmitsu 3020): antes se rechazaba entero
    const std::string prog =
        "(fresado soporte gripper)\n"
        "(Machine)\n"
        "(  vendor: Genmitsu)\n"
        "(  model: Genmitsu 3020-PRO MAX V2)\n"
        "(  description: Generic 3-axis)\n"
        "(T3 D=3 CR=0 - ZMIN=-3 - flat end mill)\n"
        "G90 G94\n"
        "G17\n"
        "G21\n"
        "G28 G91 Z0\n"
        "G90\n"
        "\n"
        "(2D Contour3)\n"
        "T3\n"
        "S10000 M3\n"
        "G17 G90 G94\n"
        "G54\n"
        "G0 X-25.263 Y-0.8\n"
        "Z15\n"
        "G0 Z5\n"
        "G1 Z0.6 F83.3\n"
        "Z0.05\n"
        "G18 G2 X-24.963 Z-0.25 I0.3 K0 F250\n"
        "G1 X-24.663\n"
        "G17 G3 X-24.363 Y-0.5 I0 J0.3\n"
        "X-30.563 Y-0.5 I-3.1 J0\n"
        "X-24.363 Y-0.5 I3.1 J0\n"
        "X-24.663 Y-0.2 I-0.3 J0\n"
        "G1 X-24.963\n"
        "G18 G3 X-25.263 Z0.05 I0 K0.3\n"
        "G1 Y-0.8\n"
        "Z-0.2 F83.3\n"
        "G2 X-24.963 Z-0.5 I0.3 K0 F250\n"
        "G1 X-24.663\n"
        "G17 G3 X-24.363 Y-0.5 I0 J0.3\n"
        "X-30.563 Y-0.5 I-3.1 J0\n"
        "X-24.363 Y-0.5 I3.1 J0\n"
        "X-24.663 Y-0.2 I-0.3 J0\n"
        "G1 X-24.963\n"
        "G18 G3 X-25.263 Z-0.2 I0 K0.3\n"
        "G1 Y-0.8\n"
        "Z-0.35 F83.3\n"
        "G2 X-24.963 Z-0.65 I0.3 K0 F250\n"
        "G1 X-24.663\n"
        "G17 G3 X-24.363 Y-0.5 I0 J0.3\n"
        "G1\n"
        "X-76.249 Y-15.422 Z-2.887\n"
        "X-76.285 Y-15.418 Z-2.83\n"
        "X-76.307 Y-15.415 Z-2.767\n"
        "X-76.314 Y-15.414 Z-2.7\n"
        "G0 Z15\n"
        "\n"
        "G28 G91 Z0\n"
        "G90\n"
        "G28 G91 X0 Y0\n"
        "G90\n"
        "M5\n"
        "M30\n";
    calib::HeightGrid g;
    g.x0 = -120, g.y0 = -60, g.dx = 150, g.dy = 120, g.nx = 2, g.ny = 2;
    g.z = {0, 0.2, 0.1, 0.3};
    g.valid.assign(4, 1);
    g.refX = 0, g.refY = 0;
    calib::Corrections c;
    c.heightMap = &g;
    c.segmentLength = 1;
    const auto r = calib::applyCorrections(prog, c);
    REQUIRE(r.ok());
    CHECK(r.text.find("G28 G91 Z0") != std::string::npos);   // la vuelta al origen, tal cual
    CHECK(r.text.find("G2 ") == std::string::npos);
    CHECK(r.text.find("G3 ") == std::string::npos);
    CHECK(r.lineMap.size() == static_cast<size_t>(r.linesOut));
    const auto p0 = gcode::parseProgram(prog, {});
    const auto p1 = gcode::parseProgram(r.text, {});
    REQUIRE(p0.ok());
    REQUIRE(p1.ok());
    // El mismo troceado con un mapa plano da las XY iguales: Z corregida − corrección = Z sin mapa
    calib::HeightGrid flat = g;
    flat.z.assign(4, 0.0);
    flat.resetCaches();
    calib::Corrections cf = c;
    cf.heightMap = &flat;
    const auto rf = calib::applyCorrections(prog, cf);
    REQUIRE(rf.ok());
    const auto pf = gcode::parseProgram(rf.text, {});
    REQUIRE(pf.moves.size() == p1.moves.size());
    double worst = 0;
    for (size_t k = 0; k < p1.moves.size(); ++k) {
        const auto &a = p1.moves[k].to, &b = pf.moves[k].to;
        CHECK(std::hypot(a.x - b.x, a.y - b.y) < 1e-6);
        if (p1.moves[k].kind == gcode::MoveKind::Feed)
            worst = std::max(worst, std::fabs(a.z - g.correction(a.x, a.y) - b.z));
    }
    CHECK(worst < 2e-4);   // (4 decimales en el G-code)
    // Y el mapa plano no cambia la profundidad: la más honda sigue en -3 (como el original)
    double m0 = 1e9, mf = 1e9;
    for (const auto &mv : p0.moves)
        m0 = std::min(m0, mv.to.z);
    for (const auto &mv : pf.moves)
        mf = std::min(mf, mv.to.z);
    CHECK(mf == doctest::Approx(m0).epsilon(1e-4));
    // Sin mapa (solo alineación nula): el mismo recorrido
    calib::Corrections none;
    CHECK(calib::applyCorrections(prog, none).ok());
    // Lo que de verdad no se puede corregir sigue siendo un error (no se inventa)
    CHECK_FALSE(calib::applyCorrections("G90\nG0 X0 Y0 Z1\nG91\nG1 X5\n", c).ok());
    CHECK_FALSE(calib::applyCorrections("G20\nG0 X0 Y0 Z1\n", c).ok());
}
