// SPDX-License-Identifier: MIT
#include <doctest.h>

#include "excellon/DrillLayer.h"

using namespace adza;
using namespace adza::excellon;

TEST_CASE("Excellon estilo KiCad (métrico, punto decimal, metalizado)")
{
    const std::string f = "M48\n"
                          "; DRILL file {KiCad 8.0} date 2026-10-01\n"
                          "; FORMAT={-:-/ absolute / metric / decimal}\n"
                          "; #@! TF.FileFunction,Plated,1,2,PTH\n"
                          "FMAT,2\n"
                          "METRIC\n"
                          "; #@! TA.AperFunction,Plated,PTH,ComponentDrill\n"
                          "T1C0.800\n"
                          "T2C1.000\n"
                          "%\n"
                          "G90\n"
                          "G05\n"
                          "T1\n"
                          "X10.0Y-5.0\n"
                          "X12.54Y-5.0\n"
                          "T2\n"
                          "X20.0Y-5.0\n"
                          "X30.0Y-5.0G85X33.0Y-5.0\n"
                          "M30\n";
    auto d = parseExcellon(f, "board-PTH.drl");
    REQUIRE(d.tools.size() == 2);
    CHECK(d.tools[1].diameter == doctest::Approx(0.8));
    CHECK(d.tools[1].plating == Plating::Plated);
    CHECK(d.filePlating == Plating::Plated);
    REQUIRE(d.hits.size() == 3);
    CHECK(d.hits[1].position.x == doctest::Approx(12.54));
    CHECK(d.hits[1].position.y == doctest::Approx(-5.0));
    CHECK(d.hits[2].tool == 2);
    REQUIRE(d.slotPaths.size() == 1);
    CHECK(d.slotPaths[0].path[1].x == doctest::Approx(33.0));
    CHECK_FALSE(hasErrors(d.diagnostics));
    CHECK(d.bounds.minX == doctest::Approx(9.6));
    CHECK(d.bounds.maxX == doctest::Approx(33.5));
}

TEST_CASE("Excellon en pulgadas con ceros omitidos")
{
    SUBCASE("INCH,TZ: se omiten los ceros a la izquierda")
    {
        auto d = parseExcellon("M48\nINCH,TZ\nT1C0.0320\n%\nT1\nX12500Y-2500\nM30\n");
        REQUIRE(d.hits.size() == 1);
        CHECK(d.hits[0].position.x == doctest::Approx(1.25 * 25.4));
        CHECK(d.hits[0].position.y == doctest::Approx(-0.25 * 25.4));
        CHECK(d.tools[1].diameter == doctest::Approx(0.032 * 25.4));
    }
    SUBCASE("INCH,LZ: se omiten los ceros finales")
    {
        auto d = parseExcellon("M48\nINCH,LZ\nT1C0.0320\n%\nT1\nX0125Y01\nM30\n");
        REQUIRE(d.hits.size() == 1);
        CHECK(d.hits[0].position.x == doctest::Approx(1.25 * 25.4));
        CHECK(d.hits[0].position.y == doctest::Approx(1.0 * 25.4));
    }
    SUBCASE("Formato explícito METRIC,TZ,000.000")
    {
        auto d = parseExcellon("M48\nMETRIC,TZ,000.000\nT1C1.0\n%\nT1\nX1000Y25500\nM30\n");
        REQUIRE(d.hits.size() == 1);
        CHECK(d.hits[0].position.x == doctest::Approx(1.0));
        CHECK(d.hits[0].position.y == doctest::Approx(25.5));
    }
}

TEST_CASE("Coordenadas modales, repetición y fresado")
{
    auto d = parseExcellon("M48\nMETRIC\nT1C1.0\nT2C2.0\n%\nT1\nX1.0Y1.0\nX2.0\nY3.0\nR2X1.0\n"
                           "T2\nG00X10.0Y10.0\nM15\nG01X20.0Y10.0\nG01X20.0Y20.0\nM16\nG05\nM30\n");
    REQUIRE(d.hits.size() == 5);
    CHECK(d.hits[1].position.x == doctest::Approx(2.0));
    CHECK(d.hits[1].position.y == doctest::Approx(1.0));
    CHECK(d.hits[2].position.y == doctest::Approx(3.0));
    CHECK(d.hits[4].position.x == doctest::Approx(4.0));
    REQUIRE(d.slotPaths.size() == 1);
    CHECK(d.slotPaths[0].path.size() == 3);
    CHECK(d.slotPaths[0].tool == 2);
}

TEST_CASE("Polígonos para visualizar taladros")
{
    auto d = parseExcellon("M48\nMETRIC\nT1C2.0\n%\nT1\nX0.0Y0.0\nX10.0Y0.0\nM30\n");
    CHECK(geo::area(d.toPolygons(0.0005)) == doctest::Approx(2 * geo::kPi).epsilon(1e-3));
}

TEST_CASE("Herramienta no definida y líneas desconocidas no provocan fallos")
{
    auto d = parseExcellon("M48\nMETRIC\n%\nT5\nX1.0Y1.0\nQQQ\nM30\n");
    CHECK(hasErrors(d.diagnostics));
}

TEST_CASE("Detección de formato Excellon")
{
    CHECK(looksLikeExcellon("M48\nMETRIC\nT1C0.8\n"));
    CHECK_FALSE(looksLikeExcellon("%FSLAX26Y26*%\n%MOMM*%\n"));
}

TEST_CASE("Cabecera sin '%' de cierre y ranura G85")
{
    auto d = parseExcellon("M48\nINCH\nT4C0.05\nG05\nT4\nX2.0872Y0.6494G85X2.1463Y0.6494\nM30\n");
    REQUIRE(d.slotPaths.size() == 1);
    CHECK(d.slotPaths[0].path[0].x == doctest::Approx(2.0872 * 25.4));
    CHECK(d.slotPaths[0].path[1].x == doctest::Approx(2.1463 * 25.4));
    CHECK_FALSE(hasErrors(d.diagnostics));
}
