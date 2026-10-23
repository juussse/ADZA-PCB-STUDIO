// SPDX-License-Identifier: MIT
// Pruebas de la Etapa E: pausas, lector/planificador de G-code y
// postprocesador GRBL.
#include <doctest.h>

#include "board/Placement.h"
#include "cam/GrblPost.h"
#include "cam/Operation.h"
#include "gcode/GcodeProgram.h"
#include "gcode/StandardJob.h"
#include "gcode/Transform.h"
#include "machine/MachineProfile.h"
#include "machine/GrblCommands.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <set>
#include <sstream>

using namespace adza;
using namespace adza::cam;
using geo::Point;

namespace {

constexpr double kPi = 3.14159265358979323846;

int count(const Diagnostics &d, Severity s)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == s;
    return n;
}

bool contains(const Diagnostics &d, const std::string &needle)
{
    for (const auto &x : d)
        if (x.message.find(needle) != std::string::npos)
            return true;
    return false;
}

tools::Tool libTool(const std::string &id)
{
    for (const auto &t : tools::defaultToolLibrary())
        if (t.id == id)
            return t;
    FAIL("herramienta no encontrada: " << id);
    return {};
}

OperationSpec op(OperationType type, const std::string &toolId, board::MachiningSide side = board::MachiningSide::Top)
{
    OperationSpec s;
    s.id = tools::newToolId();
    s.type = type;
    s.side = side;
    s.name = operationTypeName(type);
    if (!toolId.empty()) {
        s.tool = libTool(toolId);
        s.hasTool = true;
    }
    return s;
}

OperationSpec pause(bool automatic = false)
{
    OperationSpec p = defaultSpec(OperationType::Pause, {}, board::MachiningSide::Top);
    p.automatic = automatic;
    return p;
}

std::vector<ToolUse> usesOf(const std::vector<OperationSpec> &ops)
{
    std::vector<ToolUse> u;
    for (const auto &o : ops)
        u.push_back(toolUseOf(o, nullptr));
    return u;
}

std::vector<OperationSpec> sync(const std::vector<OperationSpec> &ops) { return syncAutomaticPauses(ops, usesOf(ops)); }

int pauses(const std::vector<OperationSpec> &ops)
{
    return static_cast<int>(std::count_if(ops.begin(), ops.end(), [](const OperationSpec &o) { return o.isPause(); }));
}

gcode::MotionLimits limits(double accel = 10, double rate = 1000)
{
    gcode::MotionLimits l;
    l.maxRateXY = rate;
    l.maxRateZ = rate;
    l.accelXY = accel;
    l.accelZ = accel;
    l.junctionDeviation = 0.01;
    l.plannerBlocks = 1000;
    return l;
}

} // namespace

// ===========================================================================
// Pausas automáticas
// ===========================================================================
TEST_CASE("Pausas automáticas: se insertan solo en los cambios de herramienta")
{
    auto a = op(OperationType::Isolation, "v30-0p1");
    auto b = op(OperationType::Isolation, "v30-0p1");
    auto c = op(OperationType::Contour, "em-2p0");

    SUBCASE("misma herramienta: sin pausa")
    {
        CHECK(pauses(sync({a, b})) == 0);
    }
    SUBCASE("herramientas distintas: una pausa entre ambas")
    {
        auto out = sync({a, b, c});
        REQUIRE(out.size() == 4);
        CHECK(out[2].isPause());
        CHECK(out[2].automatic);
        CHECK(out[2].pauseReason == PauseReason::ToolChange);
        CHECK(out[2].recalibrateZ);
        CHECK(out[2].pauseMessage.find("V 30") != std::string::npos);
        CHECK(out[2].pauseMessage.find("2.0 mm") != std::string::npos);
        // Volver a sincronizar no cambia nada (mismo identificador)
        auto again = sync(out);
        REQUIRE(again.size() == 4);
        CHECK(again[2].id == out[2].id);
    }
    SUBCASE("una pausa manual entre ambas evita la automática")
    {
        auto out = sync({a, pause(), c});
        CHECK(out.size() == 3);
        CHECK(pauses(out) == 1);
        CHECK_FALSE(out[1].automatic);
    }
    SUBCASE("al reordenar, la pausa que sobra desaparece")
    {
        auto out = sync({a, c, b});          // a | c | b : dos cambios
        CHECK(pauses(out) == 2);
        // El usuario mueve b junto a a: el orden queda a, b, (pausa), c
        std::vector<OperationSpec> moved;
        for (const auto &o : out)
            if (o.id != b.id)
                moved.push_back(o);
        moved.insert(moved.begin() + 1, b);
        auto re = sync(moved);
        CHECK(pauses(re) == 1);
        CHECK(re.back().id == c.id);
        CHECK(re[re.size() - 2].isPause());
    }
    SUBCASE("las pausas automáticas al principio o al final se quitan")
    {
        auto out = sync({pause(true), a, b, pause(true)});
        CHECK(pauses(out) == 0);
    }
    SUBCASE("las operaciones desactivadas no cuentan")
    {
        auto off = c;
        off.enabled = false;
        auto out = sync({a, off, b});
        CHECK(pauses(out) == 0);
        CHECK(out.size() == 3);
    }
    SUBCASE("cambio de cara con la misma herramienta: pausa de volteo")
    {
        auto bot = op(OperationType::Isolation, "v30-0p1", board::MachiningSide::Bottom);
        auto out = sync({a, bot});
        REQUIRE(pauses(out) == 1);
        CHECK(out[1].pauseReason == PauseReason::SideChange);
        CHECK_FALSE(out[1].recalibrateZ);
        CHECK(out[1].pauseMessage.find("Voltee") != std::string::npos);
    }
    SUBCASE("perforación sin generar: las brocas son desconocidas, pausa a ambos lados")
    {
        auto d = op(OperationType::Drilling, "");
        auto out = sync({a, d, b});
        CHECK(pauses(out) == 2);
    }
    SUBCASE("una pausa automática desactivada por el usuario se conserva desactivada")
    {
        auto out = sync({a, c});
        out[1].enabled = false;
        auto re = sync(out);
        REQUIRE(re.size() == 3);
        CHECK(re[1].id == out[1].id);
        CHECK_FALSE(re[1].enabled);
    }
}

TEST_CASE("Pausas: la revisión de la secuencia las ignora salvo al principio, al final o seguidas")
{
    auto a = op(OperationType::Isolation, "v30-0p1");
    auto c = op(OperationType::Contour, "em-2p0");
    CHECK(checkSequence({a, pause(), c}).empty());
    CHECK(count(checkSequence({pause(), a, c}), Severity::Info) == 1);
    CHECK(count(checkSequence({a, pause(), pause(), c}), Severity::Info) == 1);
    // Una pausa no rompe la detección del contorneado antes de otras operaciones
    CHECK(count(checkSequence({c, pause(), a}), Severity::Warning) == 1);
    // Generar una pausa no produce trayectorias ni errores
    CamContext ctx;
    auto r = generateOperation(pause(), ctx);
    CHECK(r.ok());
    CHECK(r.toolpaths.empty());
}

// ===========================================================================
// Lector y planificador
// ===========================================================================
TEST_CASE("G-code: formato de números y comentarios")
{
    CHECK(gcode::formatNumber(1.5) == "1.5");
    CHECK(gcode::formatNumber(10.0) == "10");
    CHECK(gcode::formatNumber(-0.00001) == "0");
    CHECK(gcode::formatNumber(-2.12345678) == "-2.1235");
    CHECK(gcode::asciiComment("Broca Ø 0.8 — 30° (pasada)") == "Broca D 0.8 - 30deg [pasada]");
    CHECK(gcode::asciiComment("Señal «añadida»") == "Senal 'anadida'");
    CHECK(gcode::formatDuration(45) == "45 s");
    CHECK(gcode::formatDuration(750) == "12 min 30 s");
    CHECK(gcode::formatDuration(3725) == "1 h 02 min");
}

TEST_CASE("Planificador: trapecio exacto en un movimiento recto")
{
    // 100 mm a 600 mm/min (10 mm/s) con 10 mm/s²: 1 s acelerando (5 mm),
    // 9 s a velocidad constante (90 mm) y 1 s frenando = 11 s.
    auto p = gcode::parseProgram("G21 G90\nG1 X100 F600\nM2\n", limits(10));
    REQUIRE(p.ok());
    REQUIRE(p.moves.size() == 1);
    CHECK(p.motionSeconds == doctest::Approx(11.0).epsilon(1e-9));
    // Movimiento corto sin llegar a la velocidad: 2·sqrt(L/a)
    auto q = gcode::parseProgram("G1 X2 F600\n", limits(10));
    CHECK(q.motionSeconds == doctest::Approx(2 * std::sqrt(2.0 / 10)).epsilon(1e-9));
    // Velocidad limitada por el eje: G0 a 1000 mm/min
    auto r = gcode::parseProgram("G0 X100\n", limits(1e9, 1000));
    CHECK(r.motionSeconds == doctest::Approx(6.0).epsilon(1e-6));
}

TEST_CASE("Planificador: tramos alineados no frenan, las esquinas sí")
{
    auto one = gcode::parseProgram("G1 X100 F600\n", limits(10));
    auto two = gcode::parseProgram("G1 X50 F600\nG1 X100\n", limits(10));
    CHECK(two.motionSeconds == doctest::Approx(one.motionSeconds).epsilon(1e-9));
    // Esquina de 90°: frena (con $11 = 0.01 casi hasta parar)
    auto corner = gcode::parseProgram("G1 X50 F600\nG1 Y50\n", limits(10));
    CHECK(corner.motionSeconds > one.motionSeconds + 0.5);
    // Inversión de sentido: parada total
    auto back = gcode::parseProgram("G1 X50 F600\nG1 X0\n", limits(10));
    CHECK(back.motionSeconds == doctest::Approx(2 * gcode::parseProgram("G1 X50 F600\n", limits(10)).motionSeconds));
    // Un búfer de anticipación corto con tramos diminutos es más lento
    std::ostringstream s;
    s << "G1 F600\n";
    for (int i = 1; i <= 400; ++i)
        s << "G1 X" << i * 0.25 << "\n";
    auto lim = limits(10);
    const double longBuf = gcode::parseProgram(s.str(), lim).motionSeconds;
    lim.plannerBlocks = 4;
    const double shortBuf = gcode::parseProgram(s.str(), lim).motionSeconds;
    CHECK(longBuf == doctest::Approx(11.0).epsilon(1e-6));
    CHECK(shortBuf > longBuf * 1.5);
}

TEST_CASE("Lector: arcos G2/G3 con I/J y con R")
{
    auto p = gcode::parseProgram("G1 F100\nG2 X10 Y0 I5 J0\n", limits());
    REQUIRE(p.ok());
    CHECK(p.feedLength == doctest::Approx(kPi * 5).epsilon(1e-3));
    CHECK(p.maxY == doctest::Approx(5).epsilon(1e-3));    // horario desde (0,0): pasa por arriba
    auto q = gcode::parseProgram("G1 F100\nG3 X10 Y0 R5\n", limits());
    REQUIRE(q.ok());
    CHECK(q.minY == doctest::Approx(-5).epsilon(1e-3));   // antihorario: pasa por abajo
    // Círculo completo
    auto c = gcode::parseProgram("G1 F100\nG2 X0 Y0 I5 J0\n", limits());
    CHECK(c.feedLength == doctest::Approx(2 * kPi * 5).epsilon(1e-3));
    // Radio incoherente
    auto bad = gcode::parseProgram("G1 F100\nG2 X12 Y0 I5 J0\n", limits());
    CHECK_FALSE(bad.ok());
}

TEST_CASE("Lector: órdenes que GRBL 1.1 rechaza")
{
    CHECK_FALSE(gcode::parseProgram("G81 X1 Y1 Z-1 R1 F100\n", limits()).ok());
    CHECK_FALSE(gcode::parseProgram("T1 M6\n", limits()).ok());
    CHECK_FALSE(gcode::parseProgram("G1 X10\n", limits()).ok());        // sin F
    CHECK_FALSE(gcode::parseProgram("G1 X10 Q3 F100\n", limits()).ok());
    CHECK_FALSE(gcode::parseProgram("G1 X1 X2 F100\n", limits()).ok());
    CHECK(gcode::parseProgram("G0 X1\n(comentario)\n; otro\nG1 X2 F100 ; final\nM2\n", limits()).ok());
    // Pulgadas
    auto in = gcode::parseProgram("G20\nG1 X1 F10\n", limits());
    REQUIRE(in.moves.size() == 1);
    CHECK(in.moves[0].to.x == doctest::Approx(25.4));
    CHECK(in.moves[0].feed == doctest::Approx(254));
    // Incremental
    auto inc = gcode::parseProgram("G91\nG0 X1\nG0 X1\n", limits());
    CHECK(inc.moves.back().to.x == doctest::Approx(2));
}

TEST_CASE("Lector: pausas, esperas y husillo")
{
    auto p = gcode::parseProgram("M3 S10000\nG4 P2.5\nG1 X10 F600\n(Cambie la fresa)\n(ADZA:RECALIBRAR_Z)\nM5\nG0 Z20\nM0\nM2\n",
                                 limits(1000));
    REQUIRE(p.ok());
    CHECK(p.pauseCount == 1);
    CHECK(p.dwellSeconds == doctest::Approx(2.5));
    bool marker = false, pauseText = false;
    for (const auto &e : p.events) {
        marker |= e.kind == gcode::EventKind::Marker && e.text == "ADZA:RECALIBRAR_Z";
        pauseText |= e.kind == gcode::EventKind::Pause && e.text.find("Cambie la fresa") != std::string::npos;
    }
    CHECK(marker);
    CHECK(pauseText);
    CHECK(p.moves[0].t0 == doctest::Approx(2.5));      // la espera va antes del corte
    CHECK(p.moves[0].cutting());
    CHECK_FALSE(p.moves[1].cutting());                 // tras M5
    // Posición a mitad del primer movimiento
    const double tm = 0.5 * (p.moves[0].t0 + p.moves[0].t1);
    CHECK(p.positionAt(tm).x == doctest::Approx(5).epsilon(1e-6));
}

// ===========================================================================
// Postprocesador
// ===========================================================================
namespace {

struct Fixture {
    board::BoardSetup board;
    machine::MachineProfile machine = machine::genmitsu3020ProMaxV2();
    std::vector<OperationSpec> specs;
    std::vector<OperationResult> results;

    Fixture()
    {
        board.stockOrigin = Point(5., 5.);
        board.stockWidth = 40;
        board.stockHeight = 30;
        board.stockDefined = true;
        board.thickness = 1.6;
        board.sides = board::Sides::Double;
    }

    /// Añade una operación con una trayectoria sintética (cuadrado en colocado).
    void addSquare(const std::string &toolId, board::MachiningSide side, double depth, Point origin = Point(10., 10.))
    {
        OperationSpec s = op(OperationType::Isolation, toolId, side);
        OperationResult r;
        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name;
        CutChain c;
        c.closed = true;
        for (const auto &p : {origin, Point(origin.x + 10, origin.y), Point(origin.x + 10, origin.y + 5), Point(origin.x, origin.y + 5)})
            c.pts.push_back({p.x, p.y, -depth});
        tp.chains.push_back(c);
        r.toolpaths.push_back(tp);
        specs.push_back(s);
        results.push_back(r);
    }
    void addDrills(std::initializer_list<const char *> ids)
    {
        OperationSpec s = op(OperationType::Drilling, "");
        OperationResult r;
        double x = 12;
        for (const char *id : ids) {
            Toolpath tp;
            tp.tool = libTool(id);
            tp.label = tp.tool.name;
            tp.drills.push_back({Point(x, 20.), 1.9});
            tp.drills.push_back({Point(x + 3, 20.), 1.9});
            x += 8;
            r.toolpaths.push_back(tp);
        }
        specs.push_back(s);
        results.push_back(r);
    }
    void addLaser()
    {
        OperationSpec s = op(OperationType::LaserExpose, "laser-0p1");
        OperationResult r;
        Toolpath tp;
        tp.tool = s.tool;
        tp.repeat = 2;
        CutChain a;
        a.pts = {{10, 10, 0}, {20, 10, 0}};
        CutChain b;
        b.pts = {{10, 12, 0}, {20, 12, 0}, {20, 14, 0}};
        tp.chains = {a, b};
        r.toolpaths.push_back(tp);
        specs.push_back(s);
        results.push_back(r);
    }
    void addPause(bool recal = true)
    {
        auto p = pause();
        p.recalibrateZ = recal;
        p.pauseMessage = "Cambie a la fresa de contorno";
        specs.push_back(p);
        results.emplace_back();
    }
    std::vector<PostStep> steps() const
    {
        std::vector<PostStep> v;
        for (size_t i = 0; i < specs.size(); ++i)
            v.push_back({&specs[i], specs[i].isPause() ? nullptr : &results[i], static_cast<int>(i + 1)});
        return v;
    }
    PostResult post() const
    {
        PostOptions o;
        o.programName = "prueba";
        o.appVersion = "test";
        return postProcessGrbl(steps(), board, machine, o);
    }
};

gcode::MotionLimits limitsOf(const machine::MachineProfile &m)
{
    gcode::MotionLimits l;
    l.maxRateXY = m.maxFeedXY;
    l.maxRateZ = m.maxFeedZ;
    l.accelXY = m.accelXY;
    l.accelZ = m.accelZ;
    return l;
}

bool checkSafeMillingOk(const GcodeFile &f, const machine::MachineProfile &m)
{
    gcode::MotionLimits l;
    l.maxRateXY = m.maxFeedXY;
    l.maxRateZ = m.maxFeedZ;
    auto p = gcode::parseProgram(f.text, l);
    if (!p.ok() || p.pauseCount)
        return false;
    for (const auto &mv : p.moves) {
        const bool xy = std::hypot(mv.to.x - mv.from.x, mv.to.y - mv.from.y) > 1e-9;
        if (mv.kind == gcode::MoveKind::Rapid && xy && (mv.from.z < m.safeZ - 1e-9 || mv.to.z < m.safeZ - 1e-9))
            return false;
        if (mv.kind == gcode::MoveKind::Feed && mv.to.z < 0 && mv.spindleDir != 3)
            return false;
    }
    return true;
}

bool fileHasLaserOnly(const GcodeFile &f)
{
    return f.text.find("M4 S0") != std::string::npos && f.text.find("\nM3") == std::string::npos;
}

/// Comprobaciones de seguridad comunes a cualquier programa fresado.
void checkSafeMilling(const gcode::Program &p, const machine::MachineProfile &m)
{
    for (const auto &mv : p.moves) {
        const bool xy = std::hypot(mv.to.x - mv.from.x, mv.to.y - mv.from.y) > 1e-9;
        if (mv.kind == gcode::MoveKind::Rapid && xy) {
            // Los rápidos en XY nunca van por debajo de la altura segura
            CHECK(mv.from.z >= m.safeZ - 1e-9);
            CHECK(mv.to.z >= m.safeZ - 1e-9);
        }
        if (mv.kind == gcode::MoveKind::Feed && mv.to.z < 0)
            CHECK(mv.spindleDir == 3);   // nunca se corta con el husillo parado
    }
}

} // namespace

TEST_CASE("Postprocesador: transformación a la cara y al origen del material")
{
    Fixture f;
    f.addSquare("v30-0p1", board::MachiningSide::Top, 0.08);
    auto r = f.post();
    REQUIRE(r.ok());
    REQUIRE(r.files.size() == 1);
    const auto &txt = r.files[0].text;
    CHECK(txt.find("G21 G17 G90 G94") != std::string::npos);
    CHECK(txt.find("M6") == std::string::npos);
    CHECK(txt.find("G81") == std::string::npos);
    auto p = gcode::parseProgram(txt, limitsOf(f.machine));
    REQUIRE(p.ok());
    checkSafeMilling(p, f.machine);
    // El cuadrado (10,10)-(20,15) en colocado queda en (5,5)-(15,10) en trabajo
    double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9, minZ = 0;
    for (const auto &m : p.moves)
        if (m.kind == gcode::MoveKind::Feed && m.to.z < 0) {
            minX = std::min(minX, m.to.x), maxX = std::max(maxX, m.to.x);
            minY = std::min(minY, m.to.y), maxY = std::max(maxY, m.to.y);
            minZ = std::min(minZ, m.to.z);
        }
    CHECK(minX == doctest::Approx(5));
    CHECK(maxX == doctest::Approx(15));
    CHECK(minY == doctest::Approx(5));
    CHECK(maxY == doctest::Approx(10));
    CHECK(minZ == doctest::Approx(-0.08));
    // El lazo cerrado vuelve al punto inicial
    const auto &lastCut = *std::find_if(p.moves.rbegin(), p.moves.rend(), [](const gcode::Move &m) { return m.kind == gcode::MoveKind::Feed; });
    CHECK(lastCut.to.x == doctest::Approx(5));
    CHECK(lastCut.to.y == doctest::Approx(5));
    // Termina con el husillo parado, arriba y en el origen
    CHECK(p.moves.back().to.z == doctest::Approx(f.machine.toolChangeZ));
    CHECK(p.moves.back().to.x == doctest::Approx(0));
    CHECK(txt.find("M2") != std::string::npos);
    CHECK(r.files[0].estimatedSeconds > 0);
}

TEST_CASE("Postprocesador: la cara inferior se espeja según el eje de volteo")
{
    for (auto axis : {board::FlipAxis::AroundY, board::FlipAxis::AroundX}) {
        Fixture f;
        f.board.flipAxis = axis;
        f.addSquare("v30-0p1", board::MachiningSide::Bottom, 0.08);
        auto r = f.post();
        REQUIRE(r.ok());
        auto p = gcode::parseProgram(r.files[0].text, limitsOf(f.machine));
        double minX = 1e9, maxX = -1e9, minY = 1e9, maxY = -1e9;
        for (const auto &m : p.moves)
            if (m.kind == gcode::MoveKind::Feed && m.to.z < 0) {
                minX = std::min(minX, m.to.x), maxX = std::max(maxX, m.to.x);
                minY = std::min(minY, m.to.y), maxY = std::max(maxY, m.to.y);
            }
        if (axis == board::FlipAxis::AroundY) {   // x' = 40 - x_trabajo
            CHECK(minX == doctest::Approx(25));
            CHECK(maxX == doctest::Approx(35));
            CHECK(minY == doctest::Approx(5));
        } else {                                  // y' = 30 - y_trabajo
            CHECK(minX == doctest::Approx(5));
            CHECK(minY == doctest::Approx(20));
            CHECK(maxY == doctest::Approx(25));
        }
        CHECK(r.files[0].text.find("volteada alrededor del eje") != std::string::npos);
    }
}

TEST_CASE("Postprocesador: un archivo por herramienta, sin M0")
{
    Fixture f;
    f.addSquare("v30-0p1", board::MachiningSide::Top, 0.08);
    f.addPause(true);
    f.addDrills({"dr-0p8", "dr-1p0"});          // dos brocas: archivo aparte para cada una
    f.addSquare("em-2p0", board::MachiningSide::Top, 1.0);   // sin pausa: se separa igualmente
    auto r = f.post();
    REQUIRE(r.ok());
    REQUIRE(r.files.size() == 4);
    CHECK(r.pauses == 3);
    CHECK(r.forcedPauses == 2);
    CHECK(contains(r.diagnostics, "se separa en otro archivo"));
    CHECK_FALSE(contains(r.diagnostics, "M0"));
    const char *tools[] = {"V 30", "Broca 0.8", "Broca 1.0", "2.0 mm"};
    for (size_t i = 0; i < r.files.size(); ++i) {
        const auto &file = r.files[i];
        INFO(file.name);
        CHECK(file.index == static_cast<int>(i));
        CHECK(file.count == 4);
        CHECK(file.firstTool.find(tools[i]) != std::string::npos);
        auto p = gcode::parseProgram(file.text, limitsOf(f.machine));
        REQUIRE(p.ok());
        CHECK(p.pauseCount == 0);                       // nunca hay M0 dentro de un archivo
        CHECK(file.text.find("\nM0") == std::string::npos);
        CHECK(file.text.find("M2") != std::string::npos);
        checkSafeMilling(p, f.machine);
        // El husillo arranca con espera antes del primer corte
        const size_t cut = file.text.find("G1 ");
        CHECK(file.text.find("M3 S") < cut);
        CHECK(file.text.find("G4 P") < cut);
        // Termina parado, arriba y en el origen
        CHECK(p.moves.back().to.z == doctest::Approx(f.machine.toolChangeZ));
        if (i == 0) {
            CHECK(file.beforeRunning.empty());
            CHECK_FALSE(file.toolChange);
        } else {
            CHECK_FALSE(file.beforeRunning.empty());
            CHECK(file.toolChange);
            CHECK(file.recalibrateZ);
        }
    }
    CHECK(r.files[0].name == "prueba_01_aislamiento_de_pistas.nc");
    CHECK(r.files[1].name.rfind("prueba_02_", 0) == 0);
    CHECK(r.files[1].beforeRunning.find("Cambie a la fresa") != std::string::npos);
    CHECK(r.files[1].beforeRunning.find("cero Z") != std::string::npos);
    CHECK(r.files[2].beforeRunning.find("Broca 1.0") != std::string::npos);
    CHECK(r.files[3].text.find("ANTES DE EMPEZAR") != std::string::npos);
    // Los taladros llegan a la profundidad pedida
    CHECK(gcode::parseProgram(r.files[1].text, limitsOf(f.machine)).minZ == doctest::Approx(-1.9));
}

TEST_CASE("Postprocesador: láser seguro aunque falte el modo láser")
{
    Fixture f;
    f.addLaser();
    auto r = f.post();
    REQUIRE(r.ok());
    CHECK(contains(r.diagnostics, "$32=1"));
    const auto &txt = r.files[0].text;
    CHECK(txt.find("M4 S0") != std::string::npos);
    CHECK(txt.find("M3") == std::string::npos);
    auto p = gcode::parseProgram(txt, limitsOf(f.machine));
    REQUIRE(p.ok());
    const double sPow = 0.8 * f.machine.effectiveLaserMaxS();
    int cuts = 0;
    for (const auto &m : p.moves) {
        if (m.kind == gcode::MoveKind::Rapid && std::hypot(m.to.x - m.from.x, m.to.y - m.from.y) > 1e-9)
            CHECK(m.spindle == 0);                   // apagado en todos los rápidos XY
        if (m.kind == gcode::MoveKind::Feed) {
            CHECK(m.spindle == doctest::Approx(sPow));
            CHECK(m.to.z == doctest::Approx(0));     // Z0 = foco
            ++cuts;
        }
    }
    CHECK(cuts == 2 * 3);                            // 3 tramos × 2 repeticiones
}

TEST_CASE("Postprocesador: fresado tras láser exige pausa y no deja el láser armado")
{
    Fixture f;
    f.addLaser();
    f.addSquare("em-0p8", board::MachiningSide::Top, 0.1);
    auto r = f.post();
    REQUIRE(r.ok());
    CHECK(r.forcedPauses == 1);
    REQUIRE(r.files.size() == 2);
    CHECK(fileHasLaserOnly(r.files[0]));
    auto p = gcode::parseProgram(r.files[1].text, limitsOf(f.machine));
    REQUIRE(p.ok());
    CHECK(r.files[1].text.find("M4") == std::string::npos);   // el láser no queda armado al fresar
    for (const auto &m : p.moves)
        if (m.to.z < 0)
            CHECK(m.spindleDir == 3);
}

TEST_CASE("Postprocesador: taladrado por picoteo con paso pequeño")
{
    Fixture f;
    auto drill = libTool("dr-0p8");
    drill.stepDown = 0.5;
    OperationSpec s = op(OperationType::Drilling, "");
    OperationResult res;
    Toolpath tp;
    tp.tool = drill;
    tp.drills.push_back({Point(20., 20.), 1.9});
    res.toolpaths.push_back(tp);
    f.specs.push_back(s);
    f.results.push_back(res);
    auto r = f.post();
    REQUIRE(r.ok());
    auto p = gcode::parseProgram(r.files[0].text, limitsOf(f.machine));
    int plunges = 0;
    for (const auto &m : p.moves)
        plunges += m.kind == gcode::MoveKind::Feed && m.to.z < m.from.z;
    CHECK(plunges == 4);                         // ceil(1.9 / 0.5) = 4 picoteos
    CHECK(p.minZ == doctest::Approx(-1.9));
    checkSafeMilling(p, f.machine);
}

TEST_CASE("Postprocesador: errores previos impiden exportar")
{
    Fixture f;
    f.addSquare("v30-0p1", board::MachiningSide::Top, 0.08);
    // Operación sin generar
    {
        auto steps = f.steps();
        steps[0].result = nullptr;
        auto r = postProcessGrbl(steps, f.board, f.machine, {});
        CHECK_FALSE(r.ok());
        CHECK(r.files.empty());
    }
    // Con errores
    {
        Fixture g = f;
        g.results[0].diagnostics.push_back({Severity::Error, 0, "x"});
        CHECK_FALSE(g.post().ok());
    }
    // Material sin definir
    {
        Fixture g = f;
        g.board.stockDefined = false;
        CHECK_FALSE(g.post().ok());
    }
    // Una operación desactivada no se exporta
    {
        Fixture g = f;
        g.addSquare("em-2p0", board::MachiningSide::Top, 1.0);
        g.specs[1].enabled = false;
        auto r = g.post();
        REQUIRE(r.ok());
        CHECK(r.forcedPauses == 0);
        CHECK(r.files[0].text.find("2.0 mm") == std::string::npos);
    }
    // Fuera del material
    {
        Fixture g;
        g.addSquare("v30-0p1", board::MachiningSide::Top, 0.08, Point(40., 10.));
        auto r = g.post();
        CHECK_FALSE(r.ok());
        CHECK(contains(r.diagnostics, "fuera del material"));
    }
}

TEST_CASE("Postprocesador con trayectorias reales: contorno y perforación")
{
    CamContext ctx;
    ctx.board.stockOrigin = Point(0., 0.);
    ctx.board.stockWidth = 40;
    ctx.board.stockHeight = 30;
    ctx.board.stockDefined = true;
    ctx.machine = machine::genmitsu3020ProMaxV2();
    ctx.library = tools::defaultToolLibrary();
    ctx.outlineRegion = {geo::rectangle(Point(20., 15.), 30, 20)};
    ctx.hasOutline = true;
    ctx.holes = {{Point(10., 10.), 0.8, 1}, {Point(30., 20.), 1.0, 1}};
    auto drill = defaultSpec(OperationType::Drilling, ctx.library, board::MachiningSide::Top);
    auto contour = defaultSpec(OperationType::Contour, ctx.library, board::MachiningSide::Top);
    std::vector<OperationSpec> seq = {drill, contour};
    std::vector<OperationResult> res = {generateOperation(drill, ctx), generateOperation(contour, ctx)};
    REQUIRE(res[0].ok());
    REQUIRE(res[1].ok());
    // Pausas automáticas con los resultados
    std::vector<ToolUse> uses = {toolUseOf(seq[0], &res[0]), toolUseOf(seq[1], &res[1])};
    auto synced = syncAutomaticPauses(seq, uses);
    REQUIRE(synced.size() == 3);
    CHECK(synced[1].isPause());
    CHECK(synced[1].pauseMessage.find("Broca 1.0") != std::string::npos);   // la última broca usada
    std::vector<PostStep> steps = {{&synced[0], &res[0], 1}, {&synced[1], nullptr, 2}, {&synced[2], &res[1], 3}};
    PostOptions o;
    auto r = postProcessGrbl(steps, ctx.board, ctx.machine, o);
    REQUIRE(r.ok());
    CHECK(r.pauses == 2);          // la automática + la interna entre brocas
    CHECK(r.forcedPauses == 1);
    REQUIRE(r.files.size() == 3);   // broca 0.8 | broca 1.0 | fresa de contorno
    for (size_t i = 0; i + 1 < r.files.size(); ++i)
        CHECK(checkSafeMillingOk(r.files[i], ctx.machine));
    auto p = gcode::parseProgram(r.files[2].text, limitsOf(ctx.machine));
    REQUIRE(p.ok());
    checkSafeMilling(p, ctx.machine);
    CHECK(p.minZ == doctest::Approx(-(1.6 + contour.breakthrough)));
    // La estimación con aceleraciones es mayor que la de solo avances
    double naive = 0;
    for (const auto &m : p.moves) {
        const double L = std::sqrt(std::pow(m.to.x - m.from.x, 2) + std::pow(m.to.y - m.from.y, 2) + std::pow(m.to.z - m.from.z, 2));
        const bool z = std::fabs(m.to.z - m.from.z) > 1e-9 && std::hypot(m.to.x - m.from.x, m.to.y - m.from.y) < 1e-9;
        const double rate = m.kind == gcode::MoveKind::Rapid ? (z ? ctx.machine.maxFeedZ : ctx.machine.maxFeedXY) : m.feed;
        naive += L / rate * 60;
    }
    CHECK(p.motionSeconds > naive);
    CHECK(p.motionSeconds < naive * 1.5);
}

TEST_CASE("Órdenes de GRBL para mover y fijar Z entre archivos")
{
    namespace g = machine::grbl;
    CHECK(g::jog(1, 0, 0, 500) == "$J=G91 G21 X1 F500");
    CHECK(g::jog(0, -0.1, 0.01, 300) == "$J=G91 G21 Y-0.1 Z0.01 F300");
    CHECK(g::jogToZ(20, 300) == "$J=G90 G21 Z20 F300");
    CHECK(g::setZ(0.1) == "G10 L20 P1 Z0.1");
    CHECK(g::setXYZero() == "G10 L20 P1 X0 Y0");
    machine::ProbeConfig p = machine::defaultContinuityProbe();
    p.plateThickness = 0;
    p.maxTravel = 10;
    p.seekFeed = 100;
    p.latchFeed = 20;
    p.retract = 1;
    const auto seq = g::probeZ(p, 5);
    REQUIRE(seq.size() == 7);
    CHECK(seq[0] == "G21 G91");
    CHECK(seq[1] == "G38.2 Z-10 F100");
    CHECK(seq[2] == "G0 Z1");
    CHECK(seq[3] == "G38.2 Z-2 F20");
    CHECK(seq[4] == "G90");
    CHECK(seq[5] == "G10 L20 P1 Z0");
    CHECK(seq[6] == "G0 Z5");
    // Ninguna orden de la secuencia es rechazada por el validador
    for (const auto &l : seq)
        if (l.rfind("G38", 0) != 0)
            CHECK(gcode::parseProgram(l + "\n", {}).ok());
    const auto paper = g::paperZero(0.1, 5);
    CHECK(paper[1] == "G10 L20 P1 Z0.1");
    CHECK(paper[2] == "G0 Z5.1");
}

TEST_CASE("Corte del área de trabajo: el G-code puede salir del material solo por el radio de su fresa")
{
    CamContext ctx;
    ctx.board.stockWidth = 40;
    ctx.board.stockHeight = 30;
    ctx.board.stockDefined = true;
    ctx.board.thickness = 1.6;
    ctx.machine = machine::genmitsu3020ProMaxV2();
    ctx.library = tools::defaultToolLibrary();
    auto wa = defaultSpec(OperationType::WorkAreaCut, ctx.library, board::MachiningSide::Top);
    auto res = generateOperation(wa, ctx);
    REQUIRE(res.ok());
    std::vector<PostStep> steps = {{&wa, &res, 1}};
    auto r = postProcessGrbl(steps, ctx.board, ctx.machine, {});
    CHECK(r.ok());
    // El contorneado normal sigue exportando bien
    auto contour = defaultSpec(OperationType::Contour, ctx.library, board::MachiningSide::Top);
    ctx.outlineRegion = {geo::rectangle(Point(20., 15.), 30, 20)};
    ctx.hasOutline = true;
    auto rc = generateOperation(contour, ctx);
    REQUIRE(rc.ok());
    std::vector<PostStep> s2 = {{&contour, &rc, 1}};
    CHECK(postProcessGrbl(s2, ctx.board, ctx.machine, {}).ok());
}

TEST_CASE("0.9.9: el G-code sube entre tramos a la altura de desplazamiento de la operación")
{
    CamContext ctx;
    ctx.board.stockWidth = 40;
    ctx.board.stockHeight = 30;
    ctx.board.stockDefined = true;
    ctx.board.thickness = 1.6;
    ctx.machine = machine::genmitsu3020ProMaxV2();
    ctx.library = tools::defaultToolLibrary();
    ctx.copperTop = {geo::rectangle(Point(10., 15.), 4, 4), geo::rectangle(Point(30., 15.), 4, 4)};
    auto iso = defaultSpec(OperationType::Isolation, ctx.library, board::MachiningSide::Top);
    iso.passes = 1;
    iso.travelZ = 1.5;
    auto res = generateOperation(iso, ctx);
    REQUIRE(res.ok());
    std::vector<PostStep> steps = {{&iso, &res, 1}};
    auto r = postProcessGrbl(steps, ctx.board, ctx.machine, {});
    REQUIRE(r.ok());
    auto p = gcode::parseProgram(r.files[0].text, {});
    int atTravel = 0, aboveTravel = 0;
    bool cutting = false;
    for (const auto &m : p.moves) {
        if (m.kind != gcode::MoveKind::Rapid) {
            cutting = cutting || m.to.z < 0;
            continue;
        }
        // Entre tramos (tras haber cortado y antes del final), las subidas van a Z1.5
        if (cutting && std::fabs(m.to.z - m.from.z) > 1e-9 && m.to.z > m.from.z) {
            if (std::fabs(m.to.z - 1.5) < 1e-6)
                ++atTravel;
            else
                ++aboveTravel;
        }
    }
    CHECK(atTravel >= 1);
    CHECK(aboveTravel <= 2);   // solo la subida final (altura segura y de cambio)
}


namespace {
// Programa al estilo del postprocesador «Grbl» de Fusion: dos herramientas con M6
const char *kFusionLike = "%\n"
                          "(T1  D=6 CR=0 - flat end mill)\n"
                          "G90 G94\n"
                          "G17\n"
                          "G21\n"
                          "T1 M6\n"
                          "S9000 M3\n"
                          "G0 X10 Y10\n"
                          "G0 Z5\n"
                          "G1 Z-2 F300\n"
                          "G1 X50 F800\n"
                          "G2 X60 Y20 I0 J10\n"
                          "G0 Z15\n"
                          "T2 M6 (perfil)\n"
                          "S9500 M3\n"
                          "G0 X5 Y5\n"
                          "G1 Z-13 F200\n"
                          "G1 X130 F800\n"
                          "G0 Z15\n"
                          "M30\n"
                          "%\n";

int countSev(const Diagnostics &d, Severity s)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == s;
    return n;
}

bool mentions(const Diagnostics &d, const std::string &text)
{
    for (const auto &x : d)
        if (x.message.find(text) != std::string::npos)
            return true;
    return false;
}
} // namespace

TEST_CASE("0.10.1: G-code estándar: M6 pasa a pausa M0 en la misma línea")
{
    // Sin convertir, GRBL rechazaría los M6
    CHECK_FALSE(gcode::parseProgram(kFusionLike, {}).ok());
    const auto rw = gcode::rewriteToolChanges(kFusionLike);
    REQUIRE(rw.count == 2);
    CHECK(rw.lines == std::vector<int>{6, 14});
    CHECK(rw.tools == std::vector<std::string>{"T1", "T2"});
    CHECK(countSev(rw.diagnostics, Severity::Warning) == 2);
    CHECK(rw.diagnostics[0].line == 6);
    // Mismas líneas que el original (los avisos señalan la línea del archivo)
    CHECK(std::count(rw.text.begin(), rw.text.end(), '\n') == std::count(kFusionLike, kFusionLike + std::strlen(kFusionLike), '\n'));
    std::istringstream in(rw.text);
    std::string line;
    for (int i = 1; std::getline(in, line); ++i) {
        if (i == 6) {
            CHECK(line.find("M5 M0") != std::string::npos);
            CHECK(line.find("M6") == std::string::npos);
            CHECK(line.find("T1") != std::string::npos);
        }
        if (i == 14)
            CHECK(line.find("(perfil)") != std::string::npos);   // se conservan los comentarios
    }
    // Convertido, GRBL lo acepta y hay una pausa por cambio, con el texto del cambio
    const auto p = gcode::parseProgram(rw.text, {});
    CHECK(p.ok());
    CHECK(p.pauseCount == 2);
    int pauses = 0;
    for (const auto &e : p.events)
        if (e.kind == gcode::EventKind::Pause) {
            ++pauses;
            CHECK(e.text.find("Cambio de herramienta") != std::string::npos);
        }
    CHECK(pauses == 2);
    // Sin M6 el texto no cambia
    const std::string plain = "G21\nG0 X1 Y1\nM30\n";
    CHECK(gcode::rewriteToolChanges(plain).text == plain);
    CHECK(gcode::rewriteToolChanges(plain).count == 0);
    // Un M6 dentro de un comentario no cuenta
    CHECK(gcode::rewriteToolChanges("(cambiar con M6)\nG0 X0\n").count == 0);
}

TEST_CASE("0.10.1: G-code estándar: advertencias frente al material y la máquina; lo que GRBL rechaza, errores")
{
    const auto machine = machine::genmitsu3020ProMaxV2();
    board::WorkMaterial mat;
    mat.width = 100;
    mat.height = 80;
    mat.thickness = 12;
    const auto p = gcode::parseProgram(gcode::rewriteToolChanges(kFusionLike).text, {});
    auto d = gcode::checkAgainstStock(p, mat, &machine);
    CHECK(countSev(d, Severity::Error) == 0);   // solo advertencias: se puede enviar
    CHECK(mentions(d, "Corta fuera del material"));      // X130 con el material de 100 mm
    CHECK(mentions(d, "lo atraviesa"));                  // Z-13 con 12 mm de material
    CHECK_FALSE(mentions(d, "rápido"));                  // «G0 Z15» desde el fondo es una retirada normal
    CHECK_FALSE(mentions(d, "husillo parado"));
    CHECK_FALSE(mentions(d, "por encima del máximo"));   // S9500 < 10000, F800 < 1000
    // Con un material que lo contiene todo, sin avisos de material
    mat.width = 200;
    mat.thickness = 20;
    CHECK(gcode::checkAgainstStock(p, mat, &machine).empty());

    // Rápido moviéndose dentro del material, avance con el husillo parado, avance y S excesivos
    const auto q = gcode::parseProgram("G21\nS20000 M3\nG0 X10 Y10\nG1 Z-1 F100\nG0 X20\nG1 X30 F5000\n"
                                       "M5\nG1 X40 F100\nG0 Z5\nM30\n",
                                       {});
    REQUIRE(q.ok());
    d = gcode::checkAgainstStock(q, mat, &machine);
    CHECK(mentions(d, "Movimiento rápido (G0) por debajo"));
    CHECK(mentions(d, "husillo parado"));
    CHECK(mentions(d, "Avance F5000"));
    CHECK(mentions(d, "S20000"));
    for (const auto &x : d)
        CHECK(x.severity == Severity::Warning);
    // El programa más grande que la máquina
    const auto big = gcode::parseProgram("G21\nG0 X0 Y0\nG0 X400 Y10\nM30\n", {});
    CHECK(mentions(gcode::checkAgainstStock(big, mat, &machine), "no cabe entero"));

    // Lo que GRBL 1.1 no ejecuta sigue siendo un error (bloquea el envío)
    CHECK_FALSE(gcode::parseProgram("G21\nG43 H1 Z15\n", {}).ok());
    CHECK_FALSE(gcode::parseProgram("G21\nG0 Z5\nG81 X10 Y10 Z-3 R2 F100\n", {}).ok());
    CHECK_FALSE(gcode::parseProgram("G21\nG0 X0 Y0\nG1 X10\n", {}).ok());   // sin F
    CHECK_FALSE(gcode::parseProgram("G21\n#1=5\n", {}).ok());                // variables
}

namespace {
// Pieza con rectas, un arco por I/J, un arco por R, una línea con solo X y un tramo incremental
const char *kShape = "G90 G21\n"
                     "S9000 M3\n"
                     "G0 X10 Y10\n"
                     "G1 Z-1 F300\n"
                     "G1 X40 F800\n"
                     "G2 X50 Y20 I0 J10\n"
                     "G1 Y40\n"
                     "G3 X40 Y50 R10\n"
                     "G1 X30\n"
                     "X20\n"
                     "G91\n"
                     "G1 X-10 Y-5\n"
                     "G90\n"
                     "G1 X10 Y10\n"
                     "G0 Z5\n"
                     "M30\n";

/// Cada movimiento del programa transformado coincide con el del original transformado a mano.
void sameMoves(const std::string &original, const gcode::JobTransform &jt, double px, double py)
{
    const auto a = gcode::parseProgram(original, {});
    REQUIRE(a.ok());
    const auto m = gcode::makeAffine(jt, px, py);
    const auto tr = gcode::transformProgram(original, m);
    CHECK_FALSE(hasErrors(tr.diagnostics));
    const auto b = gcode::parseProgram(tr.text, {});
    REQUIRE(b.ok());
    REQUIRE(a.moves.size() == b.moves.size());
    for (size_t i = 0; i < a.moves.size(); ++i) {
        double x, y;
        m.apply(a.moves[i].to.x, a.moves[i].to.y, x, y);
        INFO("movimiento " << i << " (línea " << a.moves[i].line << ")");
        // El G-code lleva 4 decimales: diferencias de redondeo por debajo de 1 µm
        CHECK(std::fabs(b.moves[i].to.x - x) < 1e-3);
        CHECK(std::fabs(b.moves[i].to.y - y) < 1e-3);
        CHECK(b.moves[i].to.z == doctest::Approx(a.moves[i].to.z));
        CHECK(b.moves[i].line == a.moves[i].line);
    }
}
} // namespace

TEST_CASE("0.10.2: transformar G-code: desplazar, girar, espejar y escalar, con arcos")
{
    // Sin transformación, el programa es idéntico
    CHECK(gcode::JobTransform{}.identity());
    CHECK(gcode::transformProgram(kShape, gcode::makeAffine({}, 0, 0)).text == kShape);

    gcode::JobTransform t;
    t.dx = 15;
    t.dy = -4;
    sameMoves(kShape, t, 0, 0);                   // desplazar
    t.rotationDeg = 90;
    sameMoves(kShape, t, 30, 30);                 // girar alrededor del centro
    t.rotationDeg = 37;
    sameMoves(kShape, t, 30, 30);                 // giro cualquiera
    t.mirrorX = true;
    sameMoves(kShape, t, 30, 30);                 // espejo: los arcos cambian de sentido
    t.mirrorY = true;
    sameMoves(kShape, t, 30, 30);                 // dos espejos = giro de 180°
    // El espejo invierte el sentido de los arcos (G2 ↔ G3)
    gcode::JobTransform mx;
    mx.mirrorX = true;
    const auto mirrored = gcode::transformProgram(kShape, gcode::makeAffine(mx, 30, 30)).text;
    CHECK(mirrored.find("G3 X10 Y20") != std::string::npos);   // G2 X50 Y20 reflejado en X=30
    CHECK(mirrored.find("G2 X20 Y50") != std::string::npos);   // G3 X40 Y50 → G2 X20
    // Un giro de 90° exacto: sin restos numéricos en el texto
    gcode::JobTransform r90;
    r90.rotationDeg = 90;
    const auto rotated = gcode::transformProgram("G90 G21\nG0 X10 Y0\nM30\n", gcode::makeAffine(r90, 0, 0)).text;
    CHECK(rotated.find("G0 X0 Y10") != std::string::npos);

    // Escalar: los extremos coinciden y el radio R crece con la escala
    gcode::JobTransform s;
    s.scale = 2;
    const auto sc = gcode::transformProgram(kShape, gcode::makeAffine(s, 0, 0));
    CHECK(sc.text.find("R20") != std::string::npos);
    const auto ps = gcode::parseProgram(sc.text, {});
    REQUIRE(ps.ok());
    CHECK(ps.maxX == doctest::Approx(100));
    CHECK(ps.maxY == doctest::Approx(100));
    CHECK(ps.minZ == doctest::Approx(-1));   // Z no cambia

    // Mismas líneas y comentarios conservados
    const auto withComment = gcode::transformProgram("G21\nG0 X1 Y2 (ir al inicio)\n", gcode::makeAffine(t, 0, 0)).text;
    CHECK(withComment.find("(ir al inicio)") != std::string::npos);
    CHECK(std::count(withComment.begin(), withComment.end(), '\n') == 2);
}

TEST_CASE("0.10.2: transformar G-code: pulgadas, posición desconocida y órdenes que no se transforman")
{
    // En pulgadas, el desplazamiento (en mm) se convierte
    gcode::JobTransform t;
    t.dx = 25.4;
    const auto inch = gcode::transformProgram("G20 G90\nG0 X1 Y1\nM30\n", gcode::makeAffine(t, 0, 0)).text;
    CHECK(inch.find("X2 Y1") != std::string::npos);
    // Girar una línea con solo Y sin conocer X: error (no se puede saber dónde va)
    gcode::JobTransform r;
    r.rotationDeg = 90;
    auto res = gcode::transformProgram("G21 G90\nG0 Y5\nM30\n", gcode::makeAffine(r, 0, 0));
    CHECK(hasErrors(res.diagnostics));
    // Sin giro, una línea con solo Y se puede desplazar
    gcode::JobTransform d;
    d.dy = 3;
    res = gcode::transformProgram("G21 G90\nG0 Y5\nM30\n", gcode::makeAffine(d, 0, 0));
    CHECK_FALSE(hasErrors(res.diagnostics));
    CHECK(res.text.find("G0 Y8") != std::string::npos);
    // G53, G28 y G92 se dejan tal cual, con aviso
    res = gcode::transformProgram("G21 G90\nG0 X1 Y1\nG53 G0 X0 Y0\nM30\n", gcode::makeAffine(d, 0, 0));
    CHECK(res.text.find("G53 G0 X0 Y0") != std::string::npos);
    CHECK(res.diagnostics.size() == 1);
    CHECK(res.diagnostics[0].severity == Severity::Warning);
    // Arcos en el plano XZ (G18): el parser los sigue como arcos (no como rectas)...
    const char *xz = "G21 G90 G18\nG0 X0 Y5 Z0\nG2 X10 Z0 I5 K0 F100\nG1 X12\nM30\n";
    const auto px = gcode::parseProgram(xz, {});
    REQUIRE(px.ok());
    double minZ = 0;
    for (const auto &mv : px.moves)
        minZ = std::min(minZ, mv.to.z);
    CHECK(std::fabs(std::fabs(minZ) - 5) < 0.01);   // media vuelta de radio 5 en Z
    // ...y al girar 90° se escriben como rectas con el mismo recorrido, girado
    res = gcode::transformProgram(xz, gcode::makeAffine(r, 0, 0));
    CHECK_FALSE(hasErrors(res.diagnostics));
    const auto pr = gcode::parseProgram(res.text, {});
    REQUIRE(pr.ok());
    double maxDev = 0, rMinZ = 0;
    for (const auto &mv : pr.moves) {
        rMinZ = std::min(rMinZ, mv.to.z);
        if (mv.line >= 3 && mv.kind == gcode::MoveKind::Feed && mv.to.z < -1e-6) {
            // Original: (x, 5, z) en el círculo de centro (5, 0) en XZ → girado: (−5, x, z)
            CHECK(mv.to.x == doctest::Approx(-5).epsilon(1e-6).scale(1));
            maxDev = std::max(maxDev, std::fabs(std::hypot(mv.to.y - 5, mv.to.z) - 5));
        }
    }
    CHECK(std::fabs(rMinZ - minZ) < 0.01);
    CHECK(maxDev < 0.005);
    // Las líneas de después conservan su correspondencia con el original
    REQUIRE(res.lineMap.size() > 5);
    CHECK(res.lineMap.front() == 1);
    CHECK(res.lineMap.back() == 5);
    CHECK(std::count(res.lineMap.begin(), res.lineMap.end(), 3) > 10);   // el arco ocupa varias
    // Caja de los avances (sin los rápidos de ir y volver)
    const auto p = gcode::parseProgram(kShape, {});
    double x0, y0, x1, y1;
    REQUIRE(gcode::feedBounds(p, x0, y0, x1, y1));
    CHECK(x0 == doctest::Approx(10));
    CHECK(x1 == doctest::Approx(50));
    CHECK(y1 == doctest::Approx(50));
}

TEST_CASE("0.10.4: herramientas de un G-code de Fusion (cabecera y palabras T)")
{
    const char *text = "%\n"
                       "(T1  D=6 CR=0 - ZMIN=-3 - flat end mill)\n"
                       "(T2  D=6.35 CR=0 TAPER=45deg - ZMIN=-1 - chamfer mill)\n"
                       "(T3  D=3 CR=0 - ZMIN=-12 - drill)\n"
                       "G90 G21\n"
                       "T1 M6\n"
                       "G0 X0 Y0\n"
                       "T2 M6\n"
                       "G0 X1 Y0\n"
                       "T3 M6\n"
                       "G0 X2 Y0\n"
                       "T7 M6\n"
                       "M30\n";
    const auto pt = gcode::programTools(text);
    REQUIRE(pt.byLine.size() == 5);
    CHECK(pt.byLine[0].first == 1);              // lo anterior a la primera T: con T1
    CHECK(pt.byLine[1].first == 6);
    CHECK(pt.byLine[1].second.type == tools::ToolType::EndMill);
    CHECK(pt.byLine[1].second.diameter == doctest::Approx(6));
    CHECK(pt.byLine[2].first == 8);
    CHECK(pt.byLine[2].second.type == tools::ToolType::VBit);
    CHECK(pt.byLine[2].second.angleDeg == doctest::Approx(90));   // TAPER de Fusion: el de cada lado
    CHECK(pt.byLine[2].second.diameter == doctest::Approx(6.35));
    CHECK(pt.byLine[3].second.type == tools::ToolType::Drill);
    CHECK(pt.byLine[4].second.diameter == doctest::Approx(3.175));   // T7 sin describir: la supuesta
    bool unknown = false;
    for (const auto &d : pt.diagnostics)
        unknown |= d.message.find("T7 no está descrita") != std::string::npos;
    CHECK(unknown);
    // Sin cabecera ni T: la fresa supuesta de 3,175 mm, con aviso
    const auto none = gcode::programTools("G21\nG0 X0 Y0\nM30\n");
    REQUIRE(none.byLine.size() == 1);
    CHECK(none.byLine[0].second.diameter == doctest::Approx(3.175));
    CHECK_FALSE(none.diagnostics.empty());
    // Una sola herramienta descrita y sin T: esa
    const auto one = gcode::programTools("(T4 D=2 CR=0 - flat end mill)\nG21\nG0 X0\n");
    REQUIRE(one.byLine.size() == 1);
    CHECK(one.byLine[0].second.diameter == doctest::Approx(2));
    // Colores del material: distintos por tipo
    CHECK(board::materialSurfaceColor(board::MaterialType::Wood).r != board::materialSurfaceColor(board::MaterialType::Metal).r);
}
