// SPDX-License-Identifier: MIT
// Pruebas del motor CAM con geometrías sintéticas de resultado conocido.
#include <doctest.h>

#include "board/Placement.h"
#include "cam/Operation.h"
#include "machine/GrblCommands.h"

#include <cmath>
#include <set>

using namespace adza;
using namespace adza::cam;
using geo::Path;
using geo::Paths;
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

/// Distancia de un punto a un rectángulo (0 dentro).
double distToRect(const Point &p, const geo::BBox &r)
{
    const double dx = std::max({r.minX - p.x, 0.0, p.x - r.maxX});
    const double dy = std::max({r.minY - p.y, 0.0, p.y - r.maxY});
    return std::hypot(dx, dy);
}

geo::BBox rectBox(double cx, double cy, double w, double h)
{
    geo::BBox b;
    b.extend(Point(cx - w / 2, cy - h / 2));
    b.extend(Point(cx + w / 2, cy + h / 2));
    return b;
}

CamContext baseContext()
{
    CamContext c;
    c.board.stockOrigin = Point(0., 0.);
    c.board.stockWidth = 40;
    c.board.stockHeight = 30;
    c.board.stockDefined = true;
    c.board.thickness = 1.6;
    c.machine = machine::genmitsu3020ProMaxV2();
    c.library = tools::defaultToolLibrary();
    c.arcTolerance = 0.002;
    return c;
}

tools::Tool endmill(double dia)
{
    tools::Tool t;
    t.id = tools::newToolId();
    t.name = "recta " + std::to_string(dia);
    t.type = tools::ToolType::EndMill;
    t.diameter = dia;
    t.fluteLength = 6;
    t.cutDepth = 0.1;
    t.stepDown = 0.1;
    t.feedXY = 100;
    t.feedZ = 30;
    t.spindleRpm = 10000;
    return t;
}

OperationSpec spec(OperationType type, const tools::Tool &t)
{
    OperationSpec s;
    s.id = "op";
    s.name = operationTypeName(type);
    s.type = type;
    s.tool = t;
    s.hasTool = true;
    s.side = board::MachiningSide::Top;
    return s;
}

} // namespace

TEST_CASE("Colocación del diseño y transformación de mecanizado por cara")
{
    board::DesignPlacement pl;
    pl.pivot = Point(10., 10.);
    pl.rotationDeg = 90;
    pl.offsetX = 5;
    const Point p = pl.transform().apply(Point(20., 10.));
    CHECK(p.x == doctest::Approx(15.0)); // (10,20) + (5,0)
    CHECK(p.y == doctest::Approx(20.0));
    CHECK_FALSE(pl.transform().isReflection());

    board::BoardSetup b;
    b.stockOrigin = Point(10., 20.);
    b.stockWidth = 40;
    b.stockHeight = 30;
    const auto top = board::machiningTransform(b, board::MachiningSide::Top);
    CHECK(top.apply(Point(10., 20.)).x == doctest::Approx(0));
    const auto bot = board::machiningTransform(b, board::MachiningSide::Bottom);
    CHECK(bot.isReflection());
    // Volteo alrededor de Y: la esquina inferior izquierda pasa a la derecha
    const Point q = bot.apply(Point(15., 25.));
    CHECK(q.x == doctest::Approx(35.0));
    CHECK(q.y == doctest::Approx(5.0));
    // El material sigue ocupando [0, ancho] × [0, alto]
    const Point c1 = bot.apply(Point(10., 20.)), c2 = bot.apply(Point(50., 50.));
    CHECK(std::min(c1.x, c2.x) == doctest::Approx(0));
    CHECK(std::max(c1.x, c2.x) == doctest::Approx(40));
    b.flipAxis = board::FlipAxis::AroundX;
    const Point r = board::machiningTransform(b, board::MachiningSide::Bottom).apply(Point(15., 25.));
    CHECK(r.x == doctest::Approx(5.0));
    CHECK(r.y == doctest::Approx(25.0));
}

TEST_CASE("Utilidades geométricas: islas, recorte de polilíneas, unión de contornos")
{
    Paths ring = geo::subtract({geo::rectangle(Point(0., 0.), 10, 10)}, {geo::rectangle(Point(0., 0.), 6, 6)});
    Paths withInner = geo::unite(ring, {geo::rectangle(Point(0., 0.), 2, 2)});
    CHECK(geo::splitIslands(withInner).size() == 2);

    Paths cut = geo::clipOpen({{Point(-5., 5.), Point(15., 5.)}}, {geo::rectangle(Point(5., 5.), 10, 10)});
    REQUIRE(cut.size() == 1);
    CHECK(geo::length(cut[0]) == doctest::Approx(10.0));

    // Rectángulo dibujado como 4 segmentos sueltos, en desorden y algunos invertidos
    Paths segs = {{Point(10., 0.), Point(10., 5.)}, {Point(0., 0.), Point(10., 0.)},
                  {Point(0., 5.), Point(0., 0.)}, {Point(0., 5.), Point(10., 5.)},
                  {Point(20., 20.), Point(25., 25.)}};
    Paths open;
    Paths loops = geo::joinIntoLoops(segs, 0.01, &open);
    REQUIRE(loops.size() == 1);
    CHECK(std::fabs(geo::area(loops)) == doctest::Approx(50.0));
    CHECK(open.size() == 1);
}

TEST_CASE("Aislamiento: contornos a la distancia exacta y multipasada")
{
    auto ctx = baseContext();
    const auto a = rectBox(10, 15, 4, 4), b = rectBox(30, 15, 4, 4);
    ctx.copperTop = {geo::rectangle(Point(10., 15.), 4, 4), geo::rectangle(Point(30., 15.), 4, 4)};
    auto s = spec(OperationType::Isolation, endmill(0.8));
    s.passes = 1;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    REQUIRE(r.toolpaths.size() == 1);
    const auto &tp = r.toolpaths[0];
    CHECK(tp.chains.size() == 2);
    for (const auto &c : tp.chains) {
        CHECK(c.closed);
        for (const auto &p : c.pts) {
            const double d = std::min(distToRect(Point(p.x, p.y), a), distToRect(Point(p.x, p.y), b));
            CHECK(d == doctest::Approx(0.4).epsilon(0.01));
            CHECK(p.z == doctest::Approx(-0.1));
        }
    }
    CHECK(r.conflictRegions.empty());
    CHECK(r.stats.cutLength == doctest::Approx(2 * (16 + 2 * kPi * 0.4)).epsilon(0.01));
    CHECK(r.stats.estimatedSeconds > 0);

    s.passes = 3;
    s.overlap = 0.5;
    auto r3 = generateOperation(s, ctx);
    // Las 3 pasadas de cada isla se enlazan sin subir (el paso entre anillos va por
    // la franja que se aísla de todos modos); entre islas sí se sube
    CHECK(r3.toolpaths[0].chains.size() == 2);
    CHECK(r3.stats.plunges == 2);
    s.linkPaths = false;
    CHECK(generateOperation(s, ctx).toolpaths[0].chains.size() == 6);
    s.linkPaths = true;
    double maxD = 0;
    for (const auto &c : r3.toolpaths[0].chains)
        for (const auto &p : c.pts)
            maxD = std::max(maxD, std::min(distToRect(Point(p.x, p.y), a), distToRect(Point(p.x, p.y), b)));
    CHECK(maxD == doctest::Approx(0.4 + 2 * 0.4).epsilon(0.01)); // radio + 2 pasos de 0.4
}

TEST_CASE("Aislamiento: detecta dónde la herramienta no cabe")
{
    auto ctx = baseContext();
    // Separación de 0.5 mm con una fresa de 0.8 mm
    ctx.copperTop = {geo::rectangle(Point(10., 15.), 4, 4), geo::rectangle(Point(14.5, 15.), 4, 4)};
    auto r = generateOperation(spec(OperationType::Isolation, endmill(0.8)), ctx);
    REQUIRE_FALSE(r.conflictRegions.empty());
    const auto cb = geo::bounds(r.conflictRegions);
    CHECK(cb.minX < 12.5); // entre los dos cuadrados (x de 12 a 12.5)
    CHECK(cb.maxX > 12.0);
    CHECK(count(r.diagnostics, Severity::Warning) >= 1);

    // Con 0.4 mm sí cabe
    auto r2 = generateOperation(spec(OperationType::Isolation, endmill(0.4)), ctx);
    CHECK(r2.conflictRegions.empty());
}

TEST_CASE("Aislamiento con fresa en V usa el ancho a la profundidad")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 4, 4)};
    tools::Tool v = ctx.library[0]; // V 30° punta 0.1
    REQUIRE(v.type == tools::ToolType::VBit);
    auto s = spec(OperationType::Isolation, v);
    s.depth = 0.1;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    const double w = v.effectiveWidthAt(0.1);
    for (const auto &p : r.toolpaths[0].chains[0].pts)
        CHECK(distToRect(Point(p.x, p.y), rectBox(20, 15, 4, 4)) == doctest::Approx(w / 2).epsilon(0.01));
}

TEST_CASE("Vaciado: cubre la región, no toca el cobre y estima el residuo de las esquinas")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 4, 4)};
    auto s = spec(OperationType::Clearing, endmill(2.0));
    s.overlap = 0.4;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    const auto swept = sweptArea(r.toolpaths[0], 0.002);
    // No invade el cobre
    CHECK(std::fabs(geo::area(geo::intersect(swept, ctx.copperTop))) < 0.01);
    // No sale del material
    CHECK(r.outOfBounds.empty());
    // Residuo: las 4 esquinas de 90° del material, r²(1−π/4) cada una
    CHECK(std::fabs(geo::area(r.residualRegions)) == doctest::Approx(4 * (1 - kPi / 4)).epsilon(0.08));
}

TEST_CASE("Perforación: asignación de brocas, agujeros sin broca y fresado de agujeros grandes")
{
    auto ctx = baseContext();
    ctx.holes = {{Point(5., 5.), 0.8, 1},  {Point(10., 5.), 0.8, 1}, {Point(15., 5.), 0.81, 1},
                 {Point(20., 5.), 1.0, 1}, {Point(25., 5.), 0.9, 1}, {Point(30., 15.), 3.0, 2}};
    OperationSpec s;
    s.type = OperationType::Drilling;
    s.name = "Perforación";
    s.hasTool = false;
    auto r = generateOperation(s, ctx);
    CHECK(count(r.diagnostics, Severity::Error) == 2); // Ø0.9 y Ø3.0 sin broca
    int drilled = 0;
    for (const auto &tp : r.toolpaths) {
        drilled += static_cast<int>(tp.drills.size());
        for (const auto &h : tp.drills)
            CHECK(h.depth == doctest::Approx(1.6 + 0.3));
    }
    CHECK(drilled == 4);

    // Con una fresa de 0.8 los dos restantes se fresan
    s.tool = endmill(0.8);
    s.tool.fluteLength = 6;
    s.tool.stepDown = 0.5;
    s.hasTool = true;
    auto r2 = generateOperation(s, ctx);
    CHECK(r2.ok());
    const Toolpath *milled = nullptr;
    for (const auto &tp : r2.toolpaths)
        if (tp.tool.type == tools::ToolType::EndMill)
            milled = &tp;
    REQUIRE(milled);
    // Agujero de 3 mm: círculo de radio 1.5 − 0.4 = 1.1 alrededor de (30,15)
    bool found = false;
    for (const auto &c : milled->chains) {
        const auto &p = c.pts.front();
        const double d = std::hypot(p.x - 30, p.y - 15);
        if (std::fabs(d - 1.1) < 0.01)
            found = true;
    }
    CHECK(found);

    // Solo no metalizados
    s.includePlated = false;
    auto r3 = generateOperation(s, ctx);
    int n = 0;
    for (const auto &tp : r3.toolpaths)
        n += static_cast<int>(tp.drills.size()) + static_cast<int>(tp.chains.size() > 0);
    CHECK(n == 1);
}

TEST_CASE("Contorneado: compensación de radio, pasadas por profundidad y pestañas")
{
    auto ctx = baseContext();
    ctx.outlineRegion = {geo::rectangle(Point(20., 15.), 30, 20)};
    ctx.hasOutline = true;
    auto t = endmill(2.0);
    t.stepDown = 0.4;
    auto s = spec(OperationType::Contour, t);
    s.tabCount = 4;
    s.tabHeight = 0.6;
    s.breakthrough = 0.3;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    const auto &tp = r.toolpaths[0];
    // Un único lazo exterior recorrido en 5 pasadas (1.9 mm en pasos ≤ 0.4) sin retraer
    REQUIRE(tp.chains.size() == 1);
    const auto b = tp.bounds();
    CHECK(b.width() == doctest::Approx(32.0).epsilon(1e-3));
    CHECK(b.height() == doctest::Approx(22.0).epsilon(1e-3));
    std::set<long> levelsSeen;
    int atTab = 0;
    for (const auto &p : tp.chains[0].pts) {
        levelsSeen.insert(std::lround(p.z * 100));
        atTab += std::fabs(p.z + 1.0) < 1e-9;
    }
    // Niveles −0.38, −0.76, −1.14, −1.52, −1.90 y la parte superior de la pestaña −1.00
    CHECK(levelsSeen.count(-38) == 1);
    CHECK(levelsSeen.count(-190) == 1);
    CHECK(levelsSeen.count(-100) == 1);
    CHECK(atTab >= 3 * 4 * 2); // 3 pasadas con pestañas × 4 pestañas × 2 bordes
    // Una sola penetración en las estadísticas
    CHECK(r.stats.plunges == 1);
    CHECK(tp.maxDepth() == doctest::Approx(1.9));

    // Sin pestañas: aviso
    s.tabCount = 0;
    auto r0 = generateOperation(s, ctx);
    CHECK(count(r0.diagnostics, Severity::Warning) >= 1);

    // Contorno que ocupa todo el material: la envolvente sale → error
    ctx.outlineRegion = ctx.stockRegion();
    auto bad = generateOperation(s, ctx);
    CHECK_FALSE(bad.ok());
    CHECK_FALSE(bad.outOfBounds.empty());

    // Sin contorno: error
    ctx.hasOutline = false;
    CHECK_FALSE(generateOperation(s, ctx).ok());
}

TEST_CASE("Láser: expone solo lo que se corroe y respeta el cobre")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 6, 4)};
    tools::Tool laser;
    for (const auto &t : ctx.library)
        if (t.type == tools::ToolType::Laser)
            laser = t;
    REQUIRE(laser.type == tools::ToolType::Laser);
    auto s = spec(OperationType::LaserExpose, laser);
    s.overlap = 0.3;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    const auto &tp = r.toolpaths[0];
    CHECK(tp.repeat == laser.laserPasses);
    // Ningún punto del láser invade el cobre (centro a ≥ spot/2 del cobre)
    const auto cu = rectBox(20, 15, 6, 4);
    double minD = 1e9;
    for (const auto &c : tp.chains)
        for (const auto &p : c.pts)
            minD = std::min(minD, distToRect(Point(p.x, p.y), cu));
    CHECK(minD >= laser.tipDiameter / 2 - 1e-3);
    // Lo expuesto cubre casi todo lo que debe corroerse
    const double target = 40 * 30 - 24;
    const double exposed = std::fabs(geo::area(sweptArea(tp, 0.01)));
    CHECK(exposed == doctest::Approx(target).epsilon(0.01));
    CHECK(std::fabs(geo::area(geo::intersect(sweptArea(tp, 0.01), ctx.copperTop))) < 0.05);

    // Modo anillos
    s.laserMode = LaserMode::Rings;
    s.laserRings = 4;
    auto rr = generateOperation(s, ctx);
    REQUIRE(rr.ok());
    CHECK(rr.toolpaths[0].chains.size() == 4);

    // Herramienta incompatible
    auto wrong = spec(OperationType::LaserExpose, endmill(1.0));
    CHECK_FALSE(generateOperation(wrong, ctx).ok());
}

TEST_CASE("Validaciones comunes")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 4, 4)};
    // Broca en aislamiento: incompatible
    tools::Tool drill;
    for (const auto &t : ctx.library)
        if (t.type == tools::ToolType::Drill)
            drill = t;
    CHECK_FALSE(generateOperation(spec(OperationType::Isolation, drill), ctx).ok());
    // Profundidad que atraviesa la placa
    auto s = spec(OperationType::Isolation, endmill(0.8));
    s.depth = 2.0;
    CHECK_FALSE(generateOperation(s, ctx).ok());
    // Material sin definir
    auto c2 = ctx;
    c2.board.stockDefined = false;
    CHECK_FALSE(generateOperation(spec(OperationType::Isolation, endmill(0.8)), c2).ok());
    // Cara sin cobre
    auto s3 = spec(OperationType::Isolation, endmill(0.8));
    s3.side = board::MachiningSide::Bottom;
    CHECK_FALSE(generateOperation(s3, ctx).ok());
    // Todos los generadores registrados
    CHECK(operationRegistry().size() == 9);   // incluidos los fiduciales   // cinco de fabricación + la pausa
    CHECK(isCompatible(OperationType::Contour, tools::ToolType::EndMill));
    CHECK_FALSE(isCompatible(OperationType::Contour, tools::ToolType::Laser));
}

TEST_CASE("Secuencia de operaciones")
{
    auto lib = tools::defaultToolLibrary();
    auto iso = defaultSpec(OperationType::Isolation, lib, board::MachiningSide::Bottom);
    auto drill = defaultSpec(OperationType::Drilling, lib, board::MachiningSide::Bottom);
    auto contour = defaultSpec(OperationType::Contour, lib, board::MachiningSide::Bottom);
    CHECK(iso.hasTool);
    CHECK(contour.tool.type == tools::ToolType::EndMill);

    auto warns = [](const Diagnostics &d) { return count(d, Severity::Warning); };
    CHECK(warns(checkSequence({drill, iso, contour})) == 0);
    // Contorneado antes que el aislamiento
    CHECK(warns(checkSequence({contour, iso, drill})) == 1);
    // Contorneado desactivado: sin aviso
    auto off = contour;
    off.enabled = false;
    CHECK(warns(checkSequence({off, iso, drill})) == 0);
    // Cambios de cara innecesarios
    auto isoTop = defaultSpec(OperationType::Isolation, lib, board::MachiningSide::Top);
    auto drillTop = defaultSpec(OperationType::Drilling, lib, board::MachiningSide::Top);
    CHECK(warns(checkSequence({isoTop, iso, drillTop, contour})) >= 1);
    // Láser y fresado en la misma cara
    auto laser = defaultSpec(OperationType::LaserExpose, lib, board::MachiningSide::Bottom);
    CHECK(warns(checkSequence({laser, iso})) == 1);
}

TEST_CASE("Corte del área de trabajo: rectángulo del material, esquinas redondeadas y por fuera")
{
    auto ctx = baseContext();   // material 40 × 30 en (0,0)
    auto t = endmill(2.0);
    t.stepDown = 0.8;
    auto s = spec(OperationType::WorkAreaCut, t);
    s.tabCount = 4;
    s.breakthrough = 0.3;

    // Esquinas vivas: la fresa rodea el material (centro a 1 mm del borde) sin error de «fuera del material»
    s.cornerRadius = 0;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    REQUIRE(r.toolpaths.size() == 1);
    auto b = r.toolpaths[0].bounds();
    CHECK(b.width() == doctest::Approx(42.0).epsilon(1e-3));
    CHECK(b.height() == doctest::Approx(32.0).epsilon(1e-3));
    CHECK(r.toolpaths[0].maxDepth() == doctest::Approx(1.9));

    // Con radio R: la trayectoria sigue siendo rectangular por fuera, pero el camino de la
    // esquina se aleja del vértice vivo (R + radio de fresa)
    s.cornerRadius = 5;
    auto rr = generateOperation(s, ctx);
    REQUIRE(rr.ok());
    b = rr.toolpaths[0].bounds();
    CHECK(b.width() == doctest::Approx(42.0).epsilon(1e-3));
    // En la esquina inferior izquierda, el punto más cercano a la diagonal x+y: con esquinas vivas
    // el camino llega a x+y = −2·1 (la fresa rodea el vértice); con R = 5 el arco (centro (5,5),
    // radio R + 1 = 6) llega a x+y = 10 − 6·√2 ≈ 1.515
    double minSum = 1e9;
    for (const auto &p : rr.toolpaths[0].chains[0].pts)
        minSum = std::min(minSum, p.x + p.y);
    CHECK(minSum == doctest::Approx(10 - 6 * std::sqrt(2.0)).epsilon(0.01));
    double minSumSharp = 1e9;
    for (const auto &p : r.toolpaths[0].chains[0].pts)
        minSumSharp = std::min(minSumSharp, p.x + p.y);
    CHECK(minSumSharp < -1.0);

    // Radio excesivo: se limita a la mitad del lado menor con aviso
    s.cornerRadius = 100;
    auto big = generateOperation(s, ctx);
    CHECK(big.ok());
    CHECK(count(big.diagnostics, Severity::Warning) >= 1);

    // Compatibilidad, nombre y secuencia
    CHECK(isCompatible(OperationType::WorkAreaCut, tools::ToolType::EndMill));
    CHECK_FALSE(isCompatible(OperationType::WorkAreaCut, tools::ToolType::Laser));
    auto iso = defaultSpec(OperationType::Isolation, tools::defaultToolLibrary(), board::MachiningSide::Top);
    auto wa = defaultSpec(OperationType::WorkAreaCut, tools::defaultToolLibrary(), board::MachiningSide::Top);
    CHECK(wa.cornerRadius > 0);
    CHECK(checkSequence({wa, iso}).empty());
    CHECK_FALSE(checkSequence({iso, wa}).empty());
}

TEST_CASE("0.9.9: vaciado continuo: enlaza tramos sin subir y sin tocar el cobre")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(12., 15.), 6, 6), geo::rectangle(Point(28., 15.), 4, 10)};
    auto t = endmill(0.8);
    auto s = spec(OperationType::Clearing, t);
    s.boundary = ClearBoundary::Stock;
    s.overlap = 0.4;
    s.linkPaths = false;
    auto plain = generateOperation(s, ctx);
    REQUIRE(plain.ok());
    s.linkPaths = true;
    auto linked = generateOperation(s, ctx);
    REQUIRE(linked.ok());
    INFO("tramos sin enlazar: " << plain.stats.plunges << ", enlazados: " << linked.stats.plunges);
    CHECK(linked.stats.plunges < plain.stats.plunges / 2);
    CHECK(linked.stats.estimatedSeconds < plain.stats.estimatedSeconds);
    // Lo barrido por la herramienta (enlaces incluidos) nunca toca el cobre
    const Paths swept = sweptArea(linked.toolpaths[0], 0.005);
    CHECK(std::fabs(geo::area(geo::intersect(swept, ctx.copperTop))) < 1e-3);
    // Y no sale del material
    CHECK(std::fabs(geo::area(geo::subtract(swept, ctx.stockRegion()))) < 1e-3);
    // Lo retirado es lo mismo (los enlaces van por donde se corta de todos modos)
    const double a0 = std::fabs(geo::area(sweptArea(plain.toolpaths[0], 0.005)));
    const double a1 = std::fabs(geo::area(swept));
    CHECK(a1 == doctest::Approx(a0).epsilon(0.002));
}

TEST_CASE("0.9.9: altura de desplazamiento propia de la operación")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(10., 15.), 4, 4), geo::rectangle(Point(30., 15.), 4, 4)};
    auto s = spec(OperationType::Isolation, endmill(0.8));
    s.travelZ = 0.8;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    // Por debajo de 1 mm se avisa
    CHECK(count(r.diagnostics, Severity::Warning) >= 1);
    s.travelZ = 1.5;
    auto r2 = generateOperation(s, ctx);
    REQUIRE(r2.ok());
    CHECK(count(r2.diagnostics, Severity::Warning) == 0);
    // Menos altura → menos tiempo estimado
    s.travelZ = 0;
    auto r0 = generateOperation(s, ctx);
    CHECK(r2.stats.estimatedSeconds < r0.stats.estimatedSeconds);
}

TEST_CASE("0.9.10: láser para máscara antisoldante: expone solo las aberturas (pads)")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 20, 2), geo::circle(Point(10., 15.), 1.0, 0.002),
                     geo::circle(Point(30., 15.), 1.0, 0.002)};
    tools::Tool laser;
    for (const auto &t : ctx.library)
        if (t.type == tools::ToolType::Laser)
            laser = t;
    auto s = spec(OperationType::LaserExpose, laser);
    s.laserPurpose = LaserPurpose::SolderMask;
    s.overlap = 0.3;
    // Sin capa de máscara: error que lo explica
    auto none = generateOperation(s, ctx);
    CHECK_FALSE(none.ok());
    CHECK(none.diagnostics.front().message.find("máscara") != std::string::npos);
    // Aberturas: los dos pads redondos (la pista queda cubierta por la máscara)
    ctx.maskTop = {geo::circle(Point(10., 15.), 1.1, 0.002), geo::circle(Point(30., 15.), 1.1, 0.002)};
    auto r = generateOperation(s, ctx);
    INFO((r.diagnostics.empty() ? std::string() : r.diagnostics.front().message));
    REQUIRE(r.ok());
    const Paths swept = sweptArea(r.toolpaths[0], 0.002);
    const double openArea = std::fabs(geo::area(ctx.maskTop));
    // Lo expuesto queda dentro de las aberturas y las cubre casi enteras
    CHECK(std::fabs(geo::area(geo::subtract(swept, geo::offsetRound(ctx.maskTop, 0.003, 0.002)))) < 1e-3);
    CHECK(std::fabs(geo::area(swept)) == doctest::Approx(openArea).epsilon(0.03));
    // Nada sobre la pista (entre los pads)
    CHECK(std::fabs(geo::area(geo::intersect(swept, {geo::rectangle(Point(20., 15.), 14, 2)}))) < 1e-6);
    // Expansión: aberturas más grandes
    s.maskExpansion = 0.1;
    auto rx = generateOperation(s, ctx);
    REQUIRE(rx.ok());
    CHECK(std::fabs(geo::area(sweptArea(rx.toolpaths[0], 0.002))) > std::fabs(geo::area(swept)) + 0.5);
    // Modo anillos no aplica: sigue rellenando las aberturas
    s.maskExpansion = 0;
    s.laserMode = LaserMode::Rings;
    auto rr = generateOperation(s, ctx);
    REQUIRE(rr.ok());
    CHECK(std::fabs(geo::area(sweptArea(rr.toolpaths[0], 0.002))) == doctest::Approx(openArea).epsilon(0.03));
    CHECK(std::string(laserPurposeName(LaserPurpose::SolderMask)).find("pads") != std::string::npos);
}

TEST_CASE("0.9.10: agujero de referencia del láser")
{
    auto ctx = baseContext();   // material 40 × 30 en (0,0)
    ctx.outlineRegion = {geo::rectangle(Point(20., 15.), 30, 20)};
    ctx.hasOutline = true;
    auto s = defaultSpec(OperationType::LaserRefHole, ctx.library, board::MachiningSide::Top);
    REQUIRE(s.hasTool);
    CHECK(s.tool.type == tools::ToolType::Drill);
    CHECK(s.tool.diameter == doctest::Approx(0.6));   // la broca más fina
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    CHECK(count(r.diagnostics, Severity::Warning) == 0);
    REQUIRE(r.toolpaths.size() == 1);
    REQUIRE(r.toolpaths[0].drills.size() == 1);
    const auto &h = r.toolpaths[0].drills[0];
    CHECK(h.pos.x == doctest::Approx(3));
    CHECK(h.pos.y == doctest::Approx(3));
    CHECK(h.depth == doctest::Approx(1.6 + 0.3));   // pasante
    // Dentro de la placa: aviso
    s.refHoleX = 20, s.refHoleY = 15;
    auto in = generateOperation(s, ctx);
    CHECK(in.ok());
    CHECK(count(in.diagnostics, Severity::Warning) >= 1);
    // Fuera del material: error
    s.refHoleX = 50;
    CHECK_FALSE(generateOperation(s, ctx).ok());
    // Secuencia: debe ir antes del láser
    auto laser = defaultSpec(OperationType::LaserExpose, ctx.library, board::MachiningSide::Top);
    auto ref = defaultSpec(OperationType::LaserRefHole, ctx.library, board::MachiningSide::Top);
    CHECK(checkSequence({ref, laser}).empty());
    CHECK_FALSE(checkSequence({laser, ref}).empty());
    CHECK(machine::grbl::setXYTo(3, 4.5) == "G10 L20 P1 X3 Y4.5");
}

namespace {
/// Cuántas veces cambia el recorrido de lado (x < xc / x ≥ xc) al seguir las cadenas en orden.
int sideChanges(const Toolpath &tp, double xc)
{
    int changes = 0, last = -1;
    for (const auto &c : tp.chains) {
        const int side = c.pts.front().x < xc ? 0 : 1;
        changes += last >= 0 && side != last;
        last = side;
    }
    return changes;
}
} // namespace

TEST_CASE("0.9.12: vaciado: cada zona se termina entera antes de pasar a otra")
{
    auto ctx = baseContext();
    // Una pared de cobre de lado a lado separa el material en dos zonas
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 3, 30)};
    auto s = spec(OperationType::Clearing, endmill(0.8));
    s.boundary = ClearBoundary::Stock;
    s.overlap = 0.4;
    s.linkPaths = false;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    CHECK(r.toolpaths[0].chains.size() > 10);
    CHECK(sideChanges(r.toolpaths[0], 20.0) == 1);
}

TEST_CASE("0.9.12: láser: cada zona se expone entera antes de pasar a otra")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(20., 15.), 3, 30)};
    tools::Tool laser;
    for (const auto &t : ctx.library)
        if (t.type == tools::ToolType::Laser)
            laser = t;
    auto s = spec(OperationType::LaserExpose, laser);
    s.overlap = 0.3;
    auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    CHECK(r.toolpaths[0].chains.size() > 10);
    CHECK(sideChanges(r.toolpaths[0], 20.0) == 1);
    // El relleno en zigzag local: los desplazamientos sin exponer son cortos (antes, un barrido
    // fila a fila saltaba de una zona a la otra en cada línea)
    CHECK(r.stats.rapidLength < 400);
}

TEST_CASE("0.9.12: orden de cadenas: los lazos se empiezan por el punto más cercano")
{
    std::vector<CutChain> chains;
    // Lazo cuadrado de lado 10 apilado en dos niveles
    CutChain loop;
    loop.loopLevels = 2;
    const Point3 sq[] = {{0, 0, 0}, {10, 0, 0}, {10, 10, 0}, {0, 10, 0}};
    for (double z : {-0.1, -0.2}) {
        for (const auto &q : sq)
            loop.pts.push_back({q.x, q.y, z});
        loop.pts.push_back({0, 0, z});
    }
    chains.push_back(loop);
    orderChains(chains, Point(10., 5.));
    REQUIRE(chains.size() == 1);
    const auto &c = chains[0];
    // Entra por (10,5), en mitad de un lado, y conserva las dos profundidades
    CHECK(c.pts.front().x == doctest::Approx(10.0));
    CHECK(c.pts.front().y == doctest::Approx(5.0));
    CHECK(c.pts.front().z == doctest::Approx(-0.1));
    CHECK(c.pts.back().x == doctest::Approx(10.0));
    CHECK(c.pts.back().z == doctest::Approx(-0.2));
    CHECK(c.pts.size() == 12);   // 5 vértices + cierre, por 2 niveles
}

TEST_CASE("0.9.14: evitar pasadas innecesarias: la fresa fina solo recorre lo que la gruesa no despejó")
{
    auto ctx = baseContext();
    // Dos pistas separadas 0,6 mm (la fresa de 1 mm no entra) y una isla suelta en una zona amplia
    ctx.copperTop = {geo::rectangle(Point(12.7, 15.), 5.4, 20), geo::rectangle(Point(19.3, 15.), 6.8, 20),
                     geo::rectangle(Point(33., 8.), 3, 3)};
    auto coarse = spec(OperationType::Clearing, endmill(1.0));
    coarse.id = "gruesa";
    coarse.boundary = ClearBoundary::Stock;
    coarse.overlap = 0.4;
    coarse.linkPaths = false;
    auto fine = spec(OperationType::Clearing, endmill(0.2));
    fine.id = "fina";
    fine.boundary = ClearBoundary::Stock;
    fine.overlap = 0.4;
    fine.linkPaths = false;

    const auto rc = generateOperation(coarse, ctx);
    REQUIRE(rc.ok());
    const auto full = generateOperation(fine, ctx);
    REQUIRE(full.ok());
    fine.skipCleared = true;
    // Sin operaciones anteriores no se omite nada
    const auto alone = generateOperation(fine, ctx);
    REQUIRE(alone.ok());
    CHECK(alone.stats.cutLength == doctest::Approx(full.stats.cutLength).epsilon(0.001));
    // Con la gruesa antes (resultado al día, o recalculado si no lo hay): solo lo que queda
    for (bool withResult : {true, false}) {
        auto c2 = ctx;
        PriorOperation po;
        po.spec = coarse;
        if (withResult)
            po.result = std::make_shared<OperationResult>(rc);
        c2.prior.push_back(po);
        const auto skip = generateOperation(fine, c2);
        REQUIRE(skip.ok());
        INFO("corte sin omitir: " << full.stats.cutLength << " mm, omitiendo: " << skip.stats.cutLength << " mm");
        CHECK(skip.stats.cutLength < full.stats.cutLength * 0.35);
        // Lo retirado entre las dos operaciones es lo mismo que sin omitir nada
        const Paths a = sweptArea(rc.toolpaths[0], 0.005);
        const Paths both = geo::unite(a, sweptArea(skip.toolpaths[0], 0.005));
        const Paths bothFull = geo::unite(a, sweptArea(full.toolpaths[0], 0.005));
        CHECK(std::fabs(geo::area(geo::subtract(bothFull, both))) < 0.5);
        // La fina entra en la separación estrecha y no toca el cobre
        const auto gap = geo::rectangle(Point(15.65, 15.), 0.5, 20);
        const double inGap = std::fabs(geo::area(geo::intersect(sweptArea(skip.toolpaths[0], 0.005), {gap})));
        INFO("en la separación: " << inGap << " de " << 0.5 * 20 << " mm², sin omitir "
                                    << std::fabs(geo::area(geo::intersect(sweptArea(full.toolpaths[0], 0.005), {gap}))));
        CHECK(inGap > 0.9 * std::fabs(geo::area(geo::intersect(sweptArea(full.toolpaths[0], 0.005), {gap}))));
        CHECK(std::fabs(geo::area(geo::intersect(sweptArea(skip.toolpaths[0], 0.005), ctx.copperTop))) < 1e-3);
    }
}

TEST_CASE("0.9.14: evitar pasadas innecesarias en el aislamiento")
{
    auto ctx = baseContext();
    ctx.copperTop = {geo::rectangle(Point(12.7, 15.), 5.4, 20), geo::rectangle(Point(19.3, 15.), 6.8, 20),
                     geo::rectangle(Point(33., 8.), 3, 3)};
    auto coarse = spec(OperationType::Isolation, endmill(1.0));
    coarse.id = "gruesa";
    coarse.passes = 3;
    coarse.linkPaths = false;
    auto fine = spec(OperationType::Isolation, endmill(0.2));
    fine.id = "fina";
    fine.passes = 4;
    fine.linkPaths = false;
    const auto full = generateOperation(fine, ctx);
    REQUIRE(full.ok());
    fine.skipCleared = true;
    auto c2 = ctx;
    PriorOperation po;
    po.spec = coarse;
    c2.prior.push_back(po);
    const auto skip = generateOperation(fine, c2);
    REQUIRE(skip.ok());
    CHECK(skip.stats.cutLength < full.stats.cutLength * 0.6);
    CHECK(std::fabs(geo::area(geo::intersect(sweptArea(skip.toolpaths[0], 0.005), ctx.copperTop))) < 1e-3);
    // La separación de 0,6 mm entre pistas la limpia solo la fina
    const auto gap = geo::rectangle(Point(15.65, 15.), 0.5, 20);
    const double inGap = std::fabs(geo::area(geo::intersect(sweptArea(skip.toolpaths[0], 0.005), {gap})));
    INFO("en la separación: " << inGap << " mm², sin omitir "
                                << std::fabs(geo::area(geo::intersect(sweptArea(full.toolpaths[0], 0.005), {gap}))));
    CHECK(inGap > 0.9 * std::fabs(geo::area(geo::intersect(sweptArea(full.toolpaths[0], 0.005), {gap}))));
}

TEST_CASE("0.9.15: evitar pasadas innecesarias: cada zona que falta se vacía entera antes de pasar a otra")
{
    auto ctx = baseContext();
    // Dos separaciones de 0,6 mm lejos una de otra (la fresa de 1 mm no entra); el resto lo vacía la
    // gruesa, salvo el redondeo de las cuatro esquinas del material: 6 zonas por terminar
    ctx.copperTop = {geo::rectangle(Point(6., 15.), 3, 20), geo::rectangle(Point(10.8, 15.), 5.4, 20),
                     geo::rectangle(Point(29.2, 15.), 5.4, 20), geo::rectangle(Point(34., 15.), 3, 20)};
    auto coarse = spec(OperationType::Clearing, endmill(1.0));
    coarse.id = "gruesa";
    coarse.boundary = ClearBoundary::Stock;
    coarse.overlap = 0.4;
    auto fine = spec(OperationType::Clearing, endmill(0.2));
    fine.id = "fina";
    fine.boundary = ClearBoundary::Stock;
    fine.overlap = 0.4;
    fine.linkPaths = false;
    fine.skipCleared = true;
    auto c2 = ctx;
    PriorOperation po;
    po.spec = coarse;
    c2.prior.push_back(po);
    const auto r = generateOperation(fine, c2);
    REQUIRE(r.ok());
    REQUIRE(r.toolpaths.size() == 1);
    // Zona de cada tramo: separación izquierda (0), derecha (1) o esquina (2–5)
    auto zoneOf = [](const CutChain &c) {
        const auto &q = c.pts.front();
        if (std::fabs(q.x - 7.8) < 1.5 && q.y > 3 && q.y < 27)
            return 0;
        if (std::fabs(q.x - 32.2) < 1.5 && q.y > 3 && q.y < 27)
            return 1;
        return 2 + (q.x > 20 ? 1 : 0) + (q.y > 15 ? 2 : 0);
    };
    std::set<int> zones;
    int switches = 0, last = -1, inGaps = 0;
    for (const auto &c : r.toolpaths[0].chains) {
        const int z = zoneOf(c);
        switches += last >= 0 && z != last;
        last = z;
        zones.insert(z);
        inGaps += z < 2;
    }
    CHECK(zones.size() == 6);
    CHECK(inGaps >= 4);                               // cada separación lleva varios anillos
    CHECK(switches == static_cast<int>(zones.size()) - 1);   // ninguna zona se deja a medias
    // Las dos separaciones quedan limpias y no se toca el cobre
    const Paths swept = sweptArea(r.toolpaths[0], 0.005);
    for (double x : {7.8, 32.2}) {
        const auto gap = geo::rectangle(Point(x, 15.), 0.6, 18);
        CHECK(std::fabs(geo::area(geo::intersect(swept, {gap}))) == doctest::Approx(0.6 * 18).epsilon(0.02));
    }
    CHECK(std::fabs(geo::area(geo::intersect(swept, ctx.copperTop))) < 1e-3);
    bool zonesMsg = false;
    for (const auto &d : r.diagnostics)
        zonesMsg |= d.message.find("6 zona(s)") != std::string::npos;
    CHECK(zonesMsg);
}

TEST_CASE("0.9.15: evitar pasadas innecesarias: sin saltar entre zonas que cruza un mismo anillo")
{
    auto ctx = baseContext();
    // Tres zonas amplias unidas por cuellos de 0,6 mm. La gruesa vacía las zonas amplias y deja los
    // cuellos y el redondeo de las esquinas; los anillos de la región entera pasan por todo eso.
    const Paths region = geo::uniteMany({{geo::rectangle(Point(6., 15.), 8, 8)}, {geo::rectangle(Point(20., 15.), 8, 8)},
                                         {geo::rectangle(Point(34., 15.), 8, 8)}, {geo::rectangle(Point(13., 15.), 6.2, 0.6)},
                                         {geo::rectangle(Point(27., 15.), 6.2, 0.6)}});
    ctx.copperTop = geo::subtract(ctx.stockRegion(), region);
    auto coarse = spec(OperationType::Clearing, endmill(1.0));
    coarse.id = "gruesa";
    coarse.boundary = ClearBoundary::Stock;
    coarse.overlap = 0.4;
    auto fine = spec(OperationType::Clearing, endmill(0.2));
    fine.id = "fina";
    fine.boundary = ClearBoundary::Stock;
    fine.overlap = 0.4;
    fine.linkPaths = false;
    fine.skipCleared = true;
    auto c2 = ctx;
    PriorOperation po;
    po.spec = coarse;
    c2.prior.push_back(po);
    const auto r = generateOperation(fine, c2);
    REQUIRE(r.ok());
    REQUIRE(r.toolpaths.size() == 1);
    // Zonas: los dos cuellos y las 12 esquinas de las zonas amplias (la más cercana a cada tramo)
    std::vector<Point> centres = {Point(13., 15.), Point(27., 15.)};
    for (double cx : {6., 20., 34.})
        for (double dx : {-4., 4.})
            for (double dy : {-4., 4.})
                centres.push_back(Point(cx + dx, 15. + dy));
    auto zoneOf = [&](const CutChain &c) {
        int best = 0;
        double bd = 1e9;
        for (size_t i = 0; i < centres.size(); ++i) {
            const double d = std::hypot(c.pts.front().x - centres[i].x, c.pts.front().y - centres[i].y);
            if (d < bd) {
                bd = d;
                best = static_cast<int>(i);
            }
        }
        return best;
    };
    std::set<int> zones;
    int switches = 0, last = -1;
    for (const auto &c : r.toolpaths[0].chains) {
        const int z = zoneOf(c);
        switches += last >= 0 && z != last;
        last = z;
        zones.insert(z);
    }
    INFO("zonas " << zones.size() << ", cambios de zona " << switches);
    CHECK(zones.count(0) == 1);
    CHECK(zones.count(1) == 1);
    CHECK(switches == static_cast<int>(zones.size()) - 1);   // cada zona se termina antes de ir a otra
    // Los cuellos quedan limpios
    const Paths swept = sweptArea(r.toolpaths[0], 0.005);
    for (double x : {13., 27.}) {
        const auto neck = geo::rectangle(Point(x, 15.), 5.0, 0.6);
        CHECK(std::fabs(geo::area(geo::intersect(swept, {neck}))) == doctest::Approx(5.0 * 0.6).epsilon(0.02));
    }
    CHECK(std::fabs(geo::area(geo::intersect(swept, ctx.copperTop))) < 1e-3);
}

TEST_CASE("0.9.15: enlace de tramos: rodeo por lo ya retirado cuando el camino recto toca el cobre")
{
    // Un pad en el centro y una franja retirada a su alrededor (dos lazos)
    const Paths pad = {geo::rectangle(Point(0., 0.), 2, 2)};
    auto square = [](double h) {
        CutChain c;
        c.closed = true;
        for (const auto &q : {Point3{-h, -h, -0.1}, Point3{h, -h, -0.1}, Point3{h, h, -0.1}, Point3{-h, h, -0.1}})
            c.pts.push_back(q);
        return c;
    };
    auto line = [](double x0, double y0, double x1, double y1) {
        CutChain c;
        c.pts = {{x0, y0, -0.1}, {x1, y1, -0.1}};
        return c;
    };
    auto make = [&] {
        Toolpath tp;
        tp.tool = endmill(0.4);
        // A (izquierda) termina en (−1.65, 1); B (derecha) empieza en (1.65, 1): en recto se pasa por el pad
        tp.chains = {line(-1.65, -1, -1.65, 1), line(1.65, 1, 1.65, -1), square(1.5), square(1.8)};
        return tp;
    };
    LinkParams lp;
    lp.travelZ = 5;
    lp.rapidXY = 1000;
    lp.rapidZ = 500;
    lp.arcTolerance = 0.002;
    // Sin rodeo, A y B no se unen
    lp.route = false;
    auto straightOnly = make();
    linkChains(straightOnly, lp);
    CHECK(straightOnly.chains.front().pts.size() == 2);
    // Con rodeo, se unen yendo por encima del pad, dentro de la franja retirada
    lp.route = true;
    auto routed = make();
    linkChains(routed, lp);
    const auto &first = routed.chains.front();
    REQUIRE(first.pts.size() > 4);
    double maxY = -1e9;
    for (const auto &q : first.pts)
        maxY = std::max(maxY, q.y);
    CHECK(maxY > 1.45);
    CHECK(std::fabs(geo::area(geo::intersect(sweptArea(routed, 0.002), pad))) < 1e-4);
    CHECK(std::fabs(geo::area(geo::intersect(sweptArea(straightOnly, 0.002), pad))) < 1e-4);

    // El rodeo directo: la polilínea no sale de lo permitido y respeta la longitud máxima
    const Paths band = geo::subtract({geo::rectangle(Point(0., 0.), 4.0, 4.0)}, {geo::rectangle(Point(0., 0.), 2.6, 2.6)});
    const auto path = routeInside(Point(-1.65, 1.), Point(1.65, 1.), band, 0.2, 10.0, 0.002);
    REQUIRE(path.size() >= 3);
    double len = 0;
    for (size_t k = 1; k < path.size(); ++k) {
        len += std::hypot(path[k].x - path[k - 1].x, path[k].y - path[k - 1].y);
        const Paths sw = {geo::stadium(path[k - 1], path[k], 0.2, 0.002)};
        CHECK(std::fabs(geo::area(geo::subtract(sw, band))) < 1e-4);
    }
    CHECK(len < 6.0);
    CHECK(routeInside(Point(-1.65, 1.), Point(1.65, 1.), band, 0.2, 3.5, 0.002).empty());   // no cabe en 3,5 mm
}

TEST_CASE("0.9.15: vaciado entre pads: menos subidas (ramas recorridas desde el extremo más cercano)")
{
    auto ctx = baseContext();
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 3; ++j)
            ctx.copperTop.push_back(geo::circle(Point(6. + 9 * i, 6. + 9 * j), 1.5, 0.002));
    auto s = spec(OperationType::Clearing, endmill(0.8));
    s.boundary = ClearBoundary::Stock;
    s.overlap = 0.4;
    const auto r = generateOperation(s, ctx);
    REQUIRE(r.ok());
    INFO("subidas: " << r.stats.plunges);
    CHECK(r.stats.plunges <= 22);   // 30 antes de la v0.9.15
    CHECK(std::fabs(geo::area(geo::intersect(sweptArea(r.toolpaths[0], 0.005), ctx.copperTop))) < 1e-3);
}
