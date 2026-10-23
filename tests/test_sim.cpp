// SPDX-License-Identifier: MIT
// Pruebas de la simulación de arranque de material (mapa de alturas).
#include <doctest.h>

#include "sim/MaterialSim.h"

#include <algorithm>
#include <cmath>
#include <vector>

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

TEST_CASE("HeightMap: el corte por filas da lo mismo que recorrer todo el rectángulo")
{
    // Referencia: misma fórmula, celda a celda en todo el rectángulo envolvente
    auto brute = [](sim::HeightMap &m, const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &tool,
                    std::vector<float> &z) {
        const double c = m.cell();
        const double zMin = std::min(a.z, b.z);
        const double reach = sim::toolRadiusAt(tool, -zMin);
        const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
        for (int j = 0; j < m.ny(); ++j)
            for (int i = 0; i < m.nx(); ++i) {
                const double cx = (i + 0.5) * c, cy = (j + 0.5) * c;
                double t = len2 > 1e-18 ? ((cx - a.x) * dx + (cy - a.y) * dy) / len2 : 0.0;
                t = std::clamp(t, 0.0, 1.0);
                const double d = std::hypot(cx - (a.x + t * dx), cy - (a.y + t * dy));
                if (d > reach)
                    continue;
                const double hz = sim::toolHeightForRadius(tool, d);
                if (hz < 0)
                    continue;
                const double ztip = len2 > 1e-12 ? a.z + t * (b.z - a.z) : zMin;
                const float v = std::max(-static_cast<float>(m.thickness()), static_cast<float>(ztip + hz));
                float &zz = z[static_cast<size_t>(j) * m.nx() + i];
                zz = std::min(zz, v);
            }
    };
    tools::Tool v;
    v.type = tools::ToolType::VBit;
    v.angleDeg = 30;
    v.tipDiameter = 0.1;
    v.diameter = 3.175;
    tools::Tool e;
    e.type = tools::ToolType::EndMill;
    e.diameter = 0.8;
    unsigned seed = 12345;
    auto rnd = [&seed](double lo, double hi) {
        seed = seed * 1103515245u + 12345u;
        return lo + (hi - lo) * ((seed >> 8) & 0xffff) / 65535.0;
    };
    sim::HeightMap m;
    m.reset(20, 15, 1.6, 0.05);
    std::vector<float> ref(static_cast<size_t>(m.nx()) * m.ny(), 0.0f);
    for (int k = 0; k < 60; ++k) {
        const tools::Tool &t = k % 2 ? v : e;
        cam::Point3 a{rnd(-2, 22), rnd(-2, 17), rnd(-0.3, -0.02)};
        cam::Point3 b = k % 7 == 0 ? a : cam::Point3{rnd(-2, 22), rnd(-2, 17), rnd(-0.3, -0.02)};
        if (k % 5 == 0)
            b.x = a.x;   // vertical
        if (k % 6 == 0)
            b.y = a.y;   // horizontal
        m.cut(a, b, t);
        brute(m, a, b, t, ref);
    }
    int diff = 0;
    for (int j = 0; j < m.ny(); ++j)
        for (int i = 0; i < m.nx(); ++i)
            diff += std::fabs(m.at(i, j) - ref[static_cast<size_t>(j) * m.nx() + i]) > 1e-6f;
    CHECK(diff == 0);
}

TEST_CASE("0.10.5: HeightMap: saltar el círculo ya cortado por el tramo anterior da exactamente lo mismo")
{
    tools::Tool mill;
    mill.type = tools::ToolType::EndMill;
    mill.diameter = 6;
    // Trayectoria trocoidal: arcos pequeños divididos en tramos muy cortos, a dos profundidades
    std::vector<cam::Point3> pts;
    for (double z : {-1.0, -2.5}) {
        double x = 10;
        for (int k = 0; k < 40; ++k) {
            for (int s = 0; s <= 16; ++s) {
                const double a = 3.14159265358979 * s / 16;
                pts.push_back({x + 0.4 - 0.4 * std::cos(a), 20 + 0.4 * std::sin(a), z});
            }
            x += 0.8;
        }
    }
    sim::HeightMap fast, plain;
    fast.reset(60, 40, 6, 0.05);
    plain.reset(60, 40, 6, 0.05);
    for (size_t i = 1; i < pts.size(); ++i) {
        fast.cut(pts[i - 1], pts[i], mill);
        plain.cut(pts[i - 1], pts[i], mill);
        plain.cut({0, 0, 1}, {0, 0, 1}, mill);   // tramo en el aire: rompe la continuidad (sin atajo)
    }
    REQUIRE(fast.nx() == plain.nx());
    int diff = 0, cut = 0;
    for (int j = 0; j < fast.ny(); ++j)
        for (int i = 0; i < fast.nx(); ++i) {
            diff += fast.at(i, j) != plain.at(i, j);
            cut += fast.at(i, j) < -0.5f;
        }
    CHECK(cut > 1000);
    CHECK(diff == 0);
    // Con una fresa en V no hay atajo (su profundidad depende de la distancia): también igual
    tools::Tool v;
    v.type = tools::ToolType::VBit;
    v.diameter = 3;
    v.angleDeg = 60;
    v.tipDiameter = 0.1;
    sim::HeightMap a, b;
    a.reset(60, 40, 6, 0.05);
    b.reset(60, 40, 6, 0.05);
    for (size_t i = 1; i < pts.size(); ++i) {
        a.cut(pts[i - 1], pts[i], v);
        b.cut(pts[i - 1], pts[i], v);
        b.cut({0, 0, 1}, {0, 0, 1}, v);
    }
    diff = 0;
    for (int j = 0; j < a.ny(); ++j)
        for (int i = 0; i < a.nx(); ++i)
            diff += a.at(i, j) != b.at(i, j);
    CHECK(diff == 0);
}
