// SPDX-License-Identifier: MIT
#include <doctest.h>

#include "machine/MachineProfile.h"

using namespace adza;
using namespace adza::machine;

namespace {
int errors(const Diagnostics &d)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == Severity::Error;
    return n;
}
} // namespace

TEST_CASE("Perfil Genmitsu 3020-PRO MAX V2")
{
    auto p = genmitsu3020ProMaxV2();
    CHECK(p.travelX == doctest::Approx(300));
    CHECK(p.travelY == doctest::Approx(200));
    CHECK(p.travelZ == doctest::Approx(180));
    CHECK(p.controller == ControllerType::Grbl11);
    REQUIRE(p.probes.size() == 2);
    CHECK(p.probes[0].type == ProbeType::Continuity);
    CHECK(p.probes[1].type == ProbeType::Mechanical3D);
    CHECK(errors(validate(p)) == 0);
}

TEST_CASE("Capacidades de cada tipo de sonda")
{
    auto c = defaultContinuityProbe();
    auto m = default3DProbe();
    CHECK_FALSE(c.canMeasureXY());
    CHECK(c.requiresConductiveTarget());
    CHECK(m.canMeasureXY());
    CHECK_FALSE(m.requiresConductiveTarget());
}

TEST_CASE("Validación detecta valores incoherentes")
{
    auto p = genmitsu3020ProMaxV2();
    p.travelX = 0;
    p.safeZ = 500;
    p.probes[1].tipDiameter = 0;
    p.activeProbe = 7;
    auto d = validate(p);
    CHECK(errors(d) >= 4);

    auto q = genmitsu3020ProMaxV2();
    q.name.clear();
    q.spindleMinRpm = 20000;
    CHECK(errors(validate(q)) == 2);
}
