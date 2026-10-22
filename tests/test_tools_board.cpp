// SPDX-License-Identifier: MIT
#include <doctest.h>

#include "board/BoardSetup.h"
#include "board/WorkMaterial.h"
#include "machine/MachineProfile.h"
#include "tools/Tool.h"

#include <cmath>
#include <set>

using namespace adza;
using namespace adza::tools;

static constexpr double kPiT = 3.14159265358979323846;

namespace {
int errors(const Diagnostics &d)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == Severity::Error;
    return n;
}
} // namespace

TEST_CASE("Ancho efectivo de una fresa en V")
{
    Tool v;
    v.type = ToolType::VBit;
    v.diameter = 3.175;
    v.tipDiameter = 0.1;
    v.angleDeg = 30;
    CHECK(v.effectiveWidthAt(0) == doctest::Approx(0.1));
    // w = punta + 2·p·tan(15°)
    CHECK(v.effectiveWidthAt(0.1) == doctest::Approx(0.1 + 0.2 * std::tan(15 * kPiT / 180)));
    // Inversa
    CHECK(v.depthForWidth(0.2) == doctest::Approx(0.1 / (2 * std::tan(15 * kPiT / 180))));
    CHECK(v.effectiveWidthAt(v.depthForWidth(0.3)) == doctest::Approx(0.3));
    CHECK(v.depthForWidth(0.05) < 0);   // menor que la punta
    CHECK(v.depthForWidth(5.0) < 0);    // mayor que el vástago
    // Limitado al diámetro del vástago
    CHECK(v.effectiveWidthAt(100) == doctest::Approx(3.175));

    v.angleDeg = 60;
    CHECK(v.effectiveWidthAt(0.1) == doctest::Approx(0.1 + 0.2 * std::tan(30 * kPiT / 180)));
}

TEST_CASE("Ancho efectivo de fresa recta, broca y láser")
{
    Tool e;
    e.type = ToolType::EndMill;
    e.diameter = 0.8;
    CHECK(e.effectiveWidthAt(0.5) == doctest::Approx(0.8));
    CHECK(e.depthForWidth(0.8) < 0);
    Tool l;
    l.type = ToolType::Laser;
    l.tipDiameter = 0.08;
    CHECK(l.effectiveWidthAt(0) == doctest::Approx(0.08));
    CHECK_FALSE(l.isMechanical());
}

TEST_CASE("Biblioteca inicial válida y con los cuatro tipos")
{
    auto lib = defaultToolLibrary();
    std::set<ToolType> types;
    std::set<std::string> ids;
    auto machine = machine::genmitsu3020ProMaxV2();
    for (const auto &t : lib) {
        types.insert(t.type);
        ids.insert(t.id);
        INFO(t.name);
        CHECK(errors(validate(t, &machine)) == 0);
    }
    CHECK(types.size() == 4);
    CHECK(ids.size() == lib.size()); // identificadores únicos
}

TEST_CASE("Validación de herramientas")
{
    Tool v;
    v.id = newToolId();
    v.name = "mala";
    v.type = ToolType::VBit;
    v.diameter = 3.175;
    v.tipDiameter = 4.0;  // punta mayor que el vástago
    v.angleDeg = 200;     // ángulo imposible
    CHECK(errors(validate(v)) >= 2);

    Tool e;
    e.id = newToolId();
    e.name = "recta";
    e.type = ToolType::EndMill;
    e.diameter = 1.0;
    e.cutDepth = 5;
    e.fluteLength = 3;    // más profunda que su longitud útil
    CHECK(errors(validate(e)) == 1);

    auto m = machine::genmitsu3020ProMaxV2();
    Tool f;
    f.id = newToolId();
    f.name = "rápida";
    f.feedXY = m.maxFeedXY * 2;  // excede la máquina
    CHECK(errors(validate(f)) == 0);
    CHECK(errors(validate(f, &m)) == 1);

    Tool l;
    l.id = newToolId();
    l.name = "láser";
    l.type = ToolType::Laser;
    l.tipDiameter = 0;    // sin punto
    l.laserPower = 0;     // sin potencia
    CHECK(errors(validate(l)) == 2);

    CHECK(newToolId() != newToolId());
}

TEST_CASE("Material bruto: ajustar al diseño, transformación y validación")
{
    board::BoardSetup b;
    geo::BBox design;
    design.extend(geo::Point(20., 30.));
    design.extend(geo::Point(80., 70.));
    b.margin = 5;
    b.fitStockTo(design);
    CHECK(b.stockDefined);
    CHECK(b.stockWidth == doctest::Approx(70));
    CHECK(b.stockHeight == doctest::Approx(50));
    const auto p = b.designToWork().apply(geo::Point(20., 30.));
    CHECK(p.x == doctest::Approx(5));
    CHECK(p.y == doctest::Approx(5));

    auto m = machine::genmitsu3020ProMaxV2();
    CHECK(errors(validate(b, design, &m)) == 0);

    // Diseño fuera del material
    b.stockOrigin = geo::Point(40., 30.);
    CHECK(errors(validate(b, design, &m)) == 1);

    // Material más grande que la máquina
    b.fitStockTo(design);
    b.stockWidth = 400;
    CHECK(errors(validate(b, design, &m)) == 1);

    // Espesor imposible
    board::BoardSetup c;
    c.thickness = 0;
    CHECK(errors(validate(c, {}, nullptr)) >= 1);
}

TEST_CASE("0.10.0: material base del modo Sender estándar: sondas y validación")
{
    using namespace adza::board;
    // Madera, plástico y otros no conducen: solo la sonda 3D; el metal admite las dos
    CHECK_FALSE(probesFor(MaterialType::Wood).continuity);
    CHECK(probesFor(MaterialType::Wood).probe3d);
    CHECK_FALSE(probesFor(MaterialType::Plastic).continuity);
    CHECK_FALSE(probesFor(MaterialType::Other).continuity);
    CHECK(probesFor(MaterialType::Metal).continuity);
    CHECK(probesFor(MaterialType::Metal).probe3d);
    for (MaterialType t : {MaterialType::Wood, MaterialType::Metal, MaterialType::Plastic, MaterialType::Other})
        CHECK(materialTypeFromKey(materialTypeKey(t)) == t);
    CHECK(materialTypeFromKey("desconocido") == MaterialType::Wood);

    const auto m3020 = adza::machine::genmitsu3020ProMaxV2();
    WorkMaterial m;   // 200 × 150 × 18 mm de madera
    CHECK(validate(m, &m3020).empty());
    m.width = 0;
    CHECK(adza::hasErrors(validate(m, nullptr)));
    m = WorkMaterial{};
    m.width = 400;   // más ancho que el recorrido X (300 mm): aviso, no error
    auto d = validate(m, &m3020);
    REQUIRE(d.size() == 1);
    CHECK(d[0].severity == adza::Severity::Warning);
    m = WorkMaterial{};
    m.thickness = m3020.travelZ;   // sin sitio para la herramienta
    CHECK(adza::hasErrors(validate(m, &m3020)));
    m.thickness = m3020.travelZ * 0.7;   // alto: aviso
    d = validate(m, &m3020);
    REQUIRE(d.size() == 1);
    CHECK(d[0].severity == adza::Severity::Warning);
}
