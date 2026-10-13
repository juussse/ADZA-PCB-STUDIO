// SPDX-License-Identifier: MIT
// Pruebas del intérprete Gerber con geometrías sintéticas de área conocida.
#include <doctest.h>

#include "gerber/ApertureMacro.h"
#include "gerber/GerberLayer.h"

#include <cmath>
#include <string>

using namespace adza;
using namespace adza::gerber;
using adza::geo::kPi;

namespace {

const std::string kHeaderMM = "%FSLAX26Y26*%\n%MOMM*%\n";

GerberLayer parse(const std::string &body, const std::string &header = kHeaderMM)
{
    return parseGerber(header + body + "M02*\n", "prueba.gbr", ParseOptions{0.0005});
}

double area(const GerberLayer &l) { return geo::area(l.darkArea); }

int count(const GerberLayer &l, Severity s)
{
    int n = 0;
    for (const auto &d : l.diagnostics)
        n += d.severity == s;
    return n;
}

} // namespace

TEST_CASE("Destellos de aperturas estándar")
{
    SUBCASE("Círculo")
    {
        auto l = parse("%ADD10C,1.0*%\nD10*\nX0Y0D03*\n");
        CHECK(area(l) == doctest::Approx(kPi * 0.25).epsilon(1e-3));
        CHECK(count(l, Severity::Error) == 0);
        CHECK(l.stats.flashes == 1);
    }
    SUBCASE("Círculo con agujero (antes producía diámetro 0)")
    {
        auto l = parse("%ADD10C,1.0X0.4*%\nD10*\nX0Y0D03*\n");
        CHECK(area(l) == doctest::Approx(kPi * (0.25 - 0.04)).epsilon(1e-3));
    }
    SUBCASE("Rectángulo")
    {
        auto l = parse("%ADD11R,2.0X1.0*%\nD11*\nX5000000Y5000000D03*\n");
        CHECK(area(l) == doctest::Approx(2.0));
        CHECK(l.bounds.minX == doctest::Approx(4.0));
        CHECK(l.bounds.maxY == doctest::Approx(5.5));
    }
    SUBCASE("Rectángulo con agujero")
    {
        auto l = parse("%ADD11R,2.0X1.0X0.5*%\nD11*\nX0Y0D03*\n");
        CHECK(area(l) == doctest::Approx(2.0 - kPi * 0.0625).epsilon(1e-3));
    }
    SUBCASE("Oblongo")
    {
        auto l = parse("%ADD12O,2.0X1.0*%\nD12*\nX0Y0D03*\n");
        CHECK(area(l) == doctest::Approx(1.0 + kPi * 0.25).epsilon(1e-3));
    }
    SUBCASE("Polígono regular")
    {
        auto l = parse("%ADD13P,2.0X4X0*%\nD13*\nX0Y0D03*\n");
        CHECK(area(l) == doctest::Approx(2.0));
    }
}

TEST_CASE("Trazos lineales con apertura circular y rectangular")
{
    auto l = parse("%ADD10C,0.5*%\nD10*\nG01*\nX0Y0D02*\nX10000000Y0D01*\n");
    CHECK(area(l) == doctest::Approx(10 * 0.5 + kPi * 0.0625).epsilon(1e-3));
    REQUIRE(l.strokes.size() == 1);
    CHECK(l.strokes[0].width == doctest::Approx(0.5));

    auto r = parse("%ADD10R,1.0X1.0*%\nD10*\nG01*\nX0Y0D02*\nX10000000Y0D01*\n");
    CHECK(area(r) == doctest::Approx(11.0));
}

TEST_CASE("Polilínea continua: las uniones no duplican área")
{
    auto l = parse("%ADD10C,1.0*%\nD10*\nG01*\nX0Y0D02*\nX10000000Y0D01*\nX10000000Y10000000D01*\n");
    // Dos rectángulos 10x1 que se solapan 0.5x0.5 en la esquina, dos extremos
    // semicirculares (π/8 cada uno) y un cuarto de círculo en la unión exterior (π/16).
    const double expected = 10 + 10 - 0.25 + 2 * kPi / 8 + kPi / 16;
    CHECK(area(l) == doctest::Approx(expected).epsilon(1e-3));
    CHECK(l.strokes.size() == 1);
}

TEST_CASE("Unidades en pulgadas se convierten a milímetros")
{
    auto l = parse("%ADD10R,0.1X0.1*%\nD10*\nX10000Y20000D03*\n", "%FSLAX24Y24*%\n%MOIN*%\n");
    CHECK(area(l) == doctest::Approx(2.54 * 2.54));
    CHECK((l.bounds.minX + l.bounds.maxX) / 2 == doctest::Approx(25.4));
    CHECK((l.bounds.minY + l.bounds.maxY) / 2 == doctest::Approx(50.8));
    CHECK(l.sourceUnits == Units::Inches);
}

TEST_CASE("Varios parámetros en un bloque extendido (formato antiguo)")
{
    auto l = parseGerber("%FSLAX24Y24*MOIN*%\n%ADD10C,0.1*%\nD10*\nX10000Y0D03*\nM02*\n");
    CHECK(l.sourceUnits == Units::Inches);
    CHECK((l.bounds.minX + l.bounds.maxX) / 2 == doctest::Approx(25.4));
}

TEST_CASE("Omisión de ceros finales (FSTAX)")
{
    auto l = parse("%ADD10C,0.1*%\nD10*\nX1Y25D03*\n", "%FSTAX24Y24*%\n%MOIN*%\n");
    // "1" -> 10.0000 in ; "25" -> 25.0000 in
    CHECK((l.bounds.minX + l.bounds.maxX) / 2 == doctest::Approx(254.0));
    CHECK((l.bounds.minY + l.bounds.maxY) / 2 == doctest::Approx(635.0));
}

TEST_CASE("Coordenadas modales y negativas pequeñas")
{
    auto l = parse("%ADD10C,0.1*%\nD10*\nG01*\nX5000000Y1000000D02*\nX10000000D01*\nY3000000D01*\n");
    REQUIRE(l.strokes.size() == 1);
    const auto &p = l.strokes[0].points;
    REQUIRE(p.size() == 3);
    CHECK(p[1].x == doctest::Approx(10.0));
    CHECK(p[1].y == doctest::Approx(1.0));
    CHECK(p[2].x == doctest::Approx(10.0));
    CHECK(p[2].y == doctest::Approx(3.0));
    CHECK(count(l, Severity::Error) == 0);

    auto n = parse("%ADD10C,0.001*%\nD10*\nX-500Y-500D03*\n");
    CHECK((n.bounds.minX + n.bounds.maxX) / 2 == doctest::Approx(-0.0005));
}

TEST_CASE("Palabras combinadas y obsoletas")
{
    auto l = parse("%ADD10C,0.2*%\nG54D10*\nG01X0Y0D02*\nG01X2000000Y0D01*\n");
    CHECK(l.strokes.size() == 1);
    CHECK(count(l, Severity::Error) == 0);
}

TEST_CASE("Arcos")
{
    SUBCASE("Círculo completo en modo multicuadrante")
    {
        auto l = parse("%ADD10C,0.1*%\nD10*\nG75*\nX1000000Y0D02*\nG03X1000000Y0I-1000000J0D01*\n");
        // Anillo de radio medio 1 y ancho 0.1
        CHECK(area(l) == doctest::Approx(2 * kPi * 1.0 * 0.1).epsilon(2e-3));
        CHECK(l.stats.arcDraws == 1);
    }
    SUBCASE("Semicírculo horario")
    {
        auto l = parse("%ADD10C,0.1*%\nD10*\nG75*\nX-1000000Y0D02*\nG02X1000000Y0I1000000J0D01*\n");
        REQUIRE(l.strokes.size() == 1);
        // El arco horario de (-1,0) a (1,0) con centro (0,0) pasa por (0,1)
        CHECK(l.bounds.maxY == doctest::Approx(1.05).epsilon(1e-3));
        CHECK(l.bounds.minY == doctest::Approx(-0.05).epsilon(1e-2));
    }
    SUBCASE("Un cuadrante (G74) con I/J sin signo")
    {
        auto l = parse("%ADD10C,0.1*%\nD10*\nG74*\nX1000000Y0D02*\nG03X0Y1000000I1000000J0D01*\n");
        REQUIRE(l.strokes.size() == 1);
        const auto &p = l.strokes[0].points;
        // Todos los puntos a distancia 1 del origen
        for (const auto &q : p)
            CHECK(std::hypot(q.x, q.y) == doctest::Approx(1.0).epsilon(1e-6));
    }
}

TEST_CASE("Regiones")
{
    SUBCASE("Cuadrado con agujero por corte (cut-in)")
    {
        auto l = parse("G36*\nG01*\nX0Y0D02*\nX10000000Y0D01*\nX10000000Y10000000D01*\nX0Y10000000D01*\n"
                       "X0Y0D01*\nX4000000Y4000000D01*\nX4000000Y6000000D01*\nX6000000Y6000000D01*\n"
                       "X6000000Y4000000D01*\nX4000000Y4000000D01*\nX0Y0D01*\nG37*\n");
        CHECK(area(l) == doctest::Approx(96.0));
        CHECK(l.stats.regions == 1);
    }
    SUBCASE("Región con arco (semicírculo)")
    {
        auto l = parse("G36*\nG75*\nG01*\nX-1000000Y0D02*\nX1000000Y0D01*\nG03X-1000000Y0I-1000000J0D01*\nG37*\n");
        CHECK(area(l) == doctest::Approx(kPi / 2).epsilon(1e-3));
    }
    SUBCASE("Un G01 suelto dentro de la región no la interrumpe")
    {
        auto l = parse("G36*\nX0Y0D02*\nG01*\nX1000000Y0D01*\nG01*\nX1000000Y1000000D01*\nX0Y1000000D01*\nG37*\n");
        CHECK(area(l) == doctest::Approx(1.0));
        CHECK(l.strokes.empty());
    }
    SUBCASE("Dos contornos en la misma región")
    {
        auto l = parse("G36*\nG01*\nX0Y0D02*\nX1000000Y0D01*\nX1000000Y1000000D01*\nX0Y1000000D01*\nX0Y0D01*\n"
                       "X5000000Y0D02*\nX7000000Y0D01*\nX7000000Y1000000D01*\nX5000000Y1000000D01*\nX5000000Y0D01*\nG37*\n");
        CHECK(area(l) == doctest::Approx(3.0));
    }
}

TEST_CASE("La polaridad se aplica en orden")
{
    // Cuadrado oscuro 10x10, cuadrado claro 2x2, cuadrado oscuro 1x1 encima
    const std::string sq = "%ADD10R,10X10*%\n%ADD11R,2X2*%\n%ADD12R,1X1*%\n";
    auto l = parse(sq + "D10*\nX0Y0D03*\n%LPC*%\nD11*\nX0Y0D03*\n%LPD*%\nD12*\nX0Y0D03*\n");
    CHECK(area(l) == doctest::Approx(100 - 4 + 1));
    CHECK(l.stats.clearObjects == 1);

    // Un objeto claro NO borra lo que se dibuja después
    auto m = parse(sq + "%LPC*%\nD11*\nX0Y0D03*\n%LPD*%\nD10*\nX0Y0D03*\n");
    CHECK(area(m) == doctest::Approx(100));
}

TEST_CASE("Step & repeat")
{
    auto l = parse("%ADD10R,1X1*%\n%SRX3Y2I5.0J5.0*%\nD10*\nX0Y0D03*\n%SR*%\n");
    CHECK(area(l) == doctest::Approx(6.0));
    CHECK(l.bounds.maxX == doctest::Approx(10.5));
    CHECK(l.bounds.maxY == doctest::Approx(5.5));
}

TEST_CASE("Transformaciones de objeto LR/LS/LM")
{
    auto l = parse("%ADD10R,2X1*%\n%LR90*%\n%LS2*%\nD10*\nX0Y0D03*\n");
    CHECK(area(l) == doctest::Approx(8.0));
    CHECK(l.bounds.width() == doctest::Approx(2.0));
    CHECK(l.bounds.height() == doctest::Approx(4.0));
}

TEST_CASE("Expresiones de macro")
{
    std::map<int, double> v{{1, 1.0}, {2, 4.0}};
    bool ok = true;
    CHECK(evaluateMacroExpression("$1+$1x2", v, ok) == doctest::Approx(3.0));
    CHECK(evaluateMacroExpression("(1+2)x3", v, ok) == doctest::Approx(9.0));
    CHECK(evaluateMacroExpression("-$2/2", v, ok) == doctest::Approx(-2.0));
    CHECK(evaluateMacroExpression("$9", v, ok) == doctest::Approx(0.0));
    CHECK(ok);
    evaluateMacroExpression("2x", v, ok);
    CHECK_FALSE(ok);
}

TEST_CASE("Macro RoundRect de KiCad 7+")
{
    const std::string macro = "%AMRoundRect*\n"
                              "0 Rectangle with rounded corners*\n"
                              "0 $1 Rounding radius*\n"
                              "0 $2 $3 $4 $5 $6 $7 $8 $9 X,Y pos of 4 corners*\n"
                              "0 Add a 4 corners polygon primitive as pad body*\n"
                              "4,1,4,$2,$3,$4,$5,$6,$7,$8,$9,$2,$3,0*\n"
                              "0 Add four circle primitives for the rounded corners*\n"
                              "1,1,$1+$1,$2,$3*\n1,1,$1+$1,$4,$5*\n1,1,$1+$1,$6,$7*\n1,1,$1+$1,$8,$9*\n"
                              "0 Add four rect primitives between the rounded corners*\n"
                              "20,1,$1+$1,$2,$3,$4,$5,0*\n20,1,$1+$1,$4,$5,$6,$7,0*\n"
                              "20,1,$1+$1,$6,$7,$8,$9,0*\n20,1,$1+$1,$8,$9,$2,$3,0*%\n";
    auto l = parse(macro + "%ADD10RoundRect,0.25X-0.75X-0.5X0.75X-0.5X0.75X0.5X-0.75X0.5*%\nD10*\nX0Y0D03*\n");
    // Rectángulo 2.0 x 1.5 con esquinas de radio 0.25
    CHECK(area(l) == doctest::Approx(3.0 - (4 - kPi) * 0.0625).epsilon(1e-3));
    CHECK(l.bounds.width() == doctest::Approx(2.0).epsilon(1e-3));
    CHECK(l.bounds.height() == doctest::Approx(1.5).epsilon(1e-3));
    CHECK(count(l, Severity::Warning) == 0);
    CHECK(count(l, Severity::Error) == 0);
}

TEST_CASE("Macro con exposición desactivada y térmico")
{
    auto l = parse("%AMDONUT*1,1,$1,0,0*1,0,$2,0,0*%\n%ADD10DONUT,2X1*%\nD10*\nX0Y0D03*\n");
    CHECK(area(l) == doctest::Approx(kPi * (1 - 0.25)).epsilon(1e-3));

    auto t = parse("%AMTH*7,0,0,2,1,0.2,0*%\n%ADD10TH*%\nD10*\nX0Y0D03*\n");
    // Anillo 2/1 menos dos barras de 0.2 de ancho
    const double ring = kPi * (1 - 0.25);
    const double gaps = 4 * 0.5 * 0.2; // 4 tramos de 0.5 de largo y 0.2 de ancho
    CHECK(area(t) == doctest::Approx(ring - gaps).epsilon(1e-2));
}

TEST_CASE("Unidades de macro en pulgadas")
{
    auto l = parse("%AMSQ*21,1,$1,$1,0,0,0*%\n%ADD10SQ,0.1*%\nD10*\nX0Y0D03*\n", "%FSLAX24Y24*%\n%MOIN*%\n");
    // La macro se evalúa en pulgadas y se escala: error de redondeo < 1e-5 relativo
    CHECK(area(l) == doctest::Approx(2.54 * 2.54).epsilon(1e-5));
}

TEST_CASE("Aperturas de bloque")
{
    auto l = parse("%ADD10R,1X1*%\n%ABD20*%\nD10*\nX0Y0D03*\nX2000000Y0D03*\n%AB*%\nD20*\nX0Y0D03*\nX0Y5000000D03*\n");
    CHECK(area(l) == doctest::Approx(4.0));
}

TEST_CASE("Atributos X2")
{
    auto l = parse("%TF.FileFunction,Copper,L1,Top*%\n%TF.FilePolarity,Positive*%\n%ADD10C,1*%\nD10*\nX0Y0D03*\n");
    CHECK(l.fileAttribute("FileFunction", 0) == "Copper");
    CHECK(l.fileAttribute("FileFunction", 2) == "Top");
    CHECK(l.fileAttribute("FilePolarity") == "Positive");
}

TEST_CASE("Entradas defectuosas no provocan fallos")
{
    // Apertura no definida, coordenada corrupta, sin M02, bloque sin cerrar
    auto a = parseGerber("%FSLAX26Y26*%%MOMM*%D99*X1Y1D03*XZZD01*%ADD10C,1");
    CHECK(count(a, Severity::Error) > 0);
    auto b = parseGerber("");
    CHECK(b.darkArea.empty());
    auto c = parseGerber("basura sin sentido * %%% ***");
    CHECK(c.darkArea.empty());
}

TEST_CASE("Detección de formato")
{
    CHECK(looksLikeGerber("G04 test*\n%FSLAX26Y26*%"));
    CHECK_FALSE(looksLikeGerber("M48\nMETRIC\nT1C0.8\n%\n"));
}
