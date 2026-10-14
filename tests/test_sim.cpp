// SPDX-License-Identifier: MIT
// Pruebas de la simulación de arranque de material (mapa de alturas).
#include <doctest.h>

#include "sim/MaterialSim.h"

#include <cmath>

using namespace adza;

namespace {
tools::Tool vbit()
{
    tools::Tool t;
    t.type = tools::ToolType::VBit;
    t.diameter = 3.175;
    t.tipDiameter = 0.1;
    t.angleDeg = 30;
    return t;
}
/// Ancho de la ranura a lo largo de una fila (mm).
double grooveWidth(const sim::HeightMap &m, int j, float below)
{
    int n = 0;
    for (int i = 0; i < m.nx(); ++i)
        n += m.at(i, j) < below;
    return n * m.cell();
}
} // namespace

TEST_CASE("Material: la ranura de una fresa en V tiene el ancho efectivo a esa profundidad")
{
    sim::HeightMap m;
    m.reset(10, 10, 1.6, 0.005);
    const auto t = vbit();
    m.cut({1, 5, -0.08}, {9, 5, -0.08}, t);     // ranura horizontal: se mide en vertical
    int n = 0;
    const int i = m.nx() / 2;
    for (int j = 0; j < m.ny(); ++j)
        n += m.at(i, j) < -1e-4f;
    CHECK(n * m.cell() == doctest::Approx(t.effectiveWidthAt(0.08)).epsilon(0.08));
    // Profundidad máxima en el centro
    CHECK(m.heightAt(5, 5) == doctest::Approx(-0.08).epsilon(0.02));
    // Fuera de la ranura, intacto
    CHECK(m.heightAt(5, 6) == 0.0f);
    (void)grooveWidth;
}

TEST_CASE("Material: fresa recta, broca que atraviesa, láser y movimientos en el aire")
{
    sim::HeightMap m;
    m.reset(20, 20, 1.6, 0.02);
    tools::Tool em;
    em.type = tools::ToolType::EndMill;
    em.diameter = 2.0;
    m.cut({5, 5, -0.5}, {15, 5, -0.5}, em);
    CHECK(m.heightAt(10, 5) == doctest::Approx(-0.5));
    CHECK(m.heightAt(10, 5.9) == doctest::Approx(-0.5));
    CHECK(m.heightAt(10, 6.1) == 0.0f);
    // Broca: atraviesa la placa e informa de las celdas atravesadas
    tools::Tool dr;
    dr.type = tools::ToolType::Drill;
    dr.diameter = 0.8;
    m.clearDirty();
    m.cut({10, 15, 0.5}, {10, 15, -1.9}, dr);
    CHECK(m.through(m.nx() / 2, static_cast<int>(15 / m.cell())));
    CHECK_FALSE(m.newlyThrough().empty());
    CHECK(m.dirty());
    // Láser: no rebaja, solo expone
    tools::Tool las;
    las.type = tools::ToolType::Laser;
    las.tipDiameter = 0.2;
    m.cut({2, 18, 0}, {8, 18, 0}, las);
    CHECK(m.heightAt(5, 18) == 0.0f);
    CHECK(m.exposed(static_cast<int>(5 / m.cell()), static_cast<int>(18 / m.cell())));
    // En el aire no se toca nada
    m.clearDirty();
    m.cut({1, 1, 2}, {19, 19, 2}, em);
    CHECK_FALSE(m.dirty());
    // Perfiles
    CHECK(sim::toolRadiusAt(vbit(), 0) == doctest::Approx(0.05));
    CHECK(sim::toolHeightForRadius(vbit(), 0.05 + std::tan(15 * 3.14159265358979 / 180)) == doctest::Approx(1.0));
}
