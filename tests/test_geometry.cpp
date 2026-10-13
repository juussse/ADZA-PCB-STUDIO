// SPDX-License-Identifier: MIT
#include <doctest.h>

#include "geometry/Geometry.h"

#include <cmath>

using namespace adza::geo;

TEST_CASE("Área de formas básicas")
{
    CHECK(std::fabs(area({rectangle({0, 0}, 2, 3)})) == doctest::Approx(6.0));
    // Círculo inscrito: el error de área está acotado por la tolerancia de cuerda
    const double r = 5.0;
    const double a = area({circle({1, 1}, r, 0.001)});
    CHECK(a == doctest::Approx(kPi * r * r).epsilon(1e-3));
    CHECK(a < kPi * r * r);
    CHECK(area({regularPolygon({0, 0}, 2.0, 4, 0)}) == doctest::Approx(2.0));
    CHECK(area({obround({0, 0}, 3, 1, 0.0005)}) == doctest::Approx(2.0 + kPi * 0.25).epsilon(1e-3));
    CHECK(area({obround({0, 0}, 1, 3, 0.0005)}) == doctest::Approx(2.0 + kPi * 0.25).epsilon(1e-3));
}

TEST_CASE("Las formas básicas se generan en sentido antihorario (área positiva)")
{
    CHECK(area({circle({0, 0}, 1)}) > 0);
    CHECK(area({rectangle({0, 0}, 1, 1)}) > 0);
    CHECK(area({obround({0, 0}, 2, 1)}) > 0);
    CHECK(area({regularPolygon({0, 0}, 1, 6, 30)}) > 0);
}

TEST_CASE("Error de cuerda de los arcos dentro de la tolerancia")
{
    for (double r : {0.1, 1.0, 25.0, 150.0}) {
        const double tol = 0.002;
        Path p = arcPoints({0, 0}, r, 0, 2 * kPi, tol);
        for (size_t i = 1; i < p.size(); ++i) {
            Point m((p[i].x + p[i - 1].x) / 2, (p[i].y + p[i - 1].y) / 2);
            const double sag = r - std::hypot(m.x, m.y);
            CHECK(sag <= tol + 1e-12);
        }
    }
}

TEST_CASE("Booleanas y desplazamientos")
{
    Paths sq = {rectangle({0, 0}, 10, 10)};
    Paths hole = {rectangle({0, 0}, 2, 2)};
    CHECK(area(subtract(sq, hole)) == doctest::Approx(96.0));
    CHECK(area(unite(sq, {rectangle({5, 0}, 10, 10)})) == doctest::Approx(150.0));
    CHECK(area(intersect(sq, {rectangle({5, 0}, 10, 10)})) == doctest::Approx(50.0));
    // Trazo de 10 mm con radio 0.25: rectángulo + dos semicírculos
    Paths line = inflateOpenRound({{Point(0, 0), Point(10, 0)}}, 0.25, 0.0005);
    CHECK(area(line) == doctest::Approx(10 * 0.5 + kPi * 0.0625).epsilon(1e-3));
    // Desplazamiento de un cuadrado 10x10 por 1 mm con esquinas redondas
    CHECK(area(offsetRound(sq, 1.0, 0.0005)) == doctest::Approx(100 + 4 * 10 + kPi).epsilon(1e-3));
    CHECK(area(offsetRound(sq, -1.0)) == doctest::Approx(64.0));
}

TEST_CASE("Transformaciones 2D")
{
    auto t = Transform2D::translation(3, 4) * Transform2D::rotation(kPi / 2);
    Point p = t.apply(Point(1, 0));
    CHECK(p.x == doctest::Approx(3));
    CHECK(p.y == doctest::Approx(5));

    auto inv = t.inverse();
    Point q = inv.apply(p);
    CHECK(q.x == doctest::Approx(1));
    CHECK(q.y == doctest::Approx(0));

    auto mx = Transform2D::mirrorAboutVertical(50);
    CHECK(mx.apply(Point(10, 7)).x == doctest::Approx(90));
    CHECK(mx.apply(Point(10, 7)).y == doctest::Approx(7));
    CHECK(mx.isReflection());
    // Dos reflexiones sobre el mismo eje = identidad
    CHECK((mx * mx).isIdentity());

    auto my = Transform2D::mirrorAboutHorizontal(20);
    CHECK(my.apply(Point(1, 5)).y == doctest::Approx(35));

    auto rp = Transform2D::rotationAbout(kPi, Point(1, 1));
    CHECK(rp.apply(Point(2, 1)).x == doctest::Approx(0));
    CHECK(rp.apply(Point(2, 1)).y == doctest::Approx(1));

    BBox b = bounds(Paths{rectangle({1, 2}, 4, 6)});
    CHECK(b.valid);
    CHECK(b.width() == doctest::Approx(4));
    CHECK(b.height() == doctest::Approx(6));
}

TEST_CASE("Envolvente convexa")
{
    Path h = convexHull({Point(0., 0.), Point(2., 0.), Point(1., 1.), Point(2., 2.), Point(0., 2.), Point(1., 0.5)});
    CHECK(h.size() == 4);
    CHECK(area({h}) == doctest::Approx(4.0));
}

TEST_CASE("Estadio = segmento engrosado con extremos redondos")
{
    Path s = stadium(Point(0., 0.), Point(10., 0.), 0.25, 0.0005);
    CHECK(area({s}) > 0);
    CHECK(area({s}) == doctest::Approx(10 * 0.5 + kPi * 0.0625).epsilon(1e-3));
    // Diagonal: misma área
    Path d = stadium(Point(1., 1.), Point(7., 9.), 0.25, 0.0005);
    CHECK(area({d}) == doctest::Approx(10 * 0.5 + kPi * 0.0625).epsilon(1e-3));
    // Unión de estadios de una polilínea = engrosamiento redondo de Clipper
    Path poly = {Point(0., 0.), Point(10., 0.), Point(10., 10.), Point(3., 4.)};
    std::vector<Paths> parts;
    for (size_t i = 1; i < poly.size(); ++i)
        parts.push_back({stadium(poly[i - 1], poly[i], 0.4, 0.0005)});
    const double a1 = area(uniteMany(parts));
    const double a2 = area(inflateOpenRound({poly}, 0.4, 0.0005));
    CHECK(a1 == doctest::Approx(a2).epsilon(1e-3));
}
