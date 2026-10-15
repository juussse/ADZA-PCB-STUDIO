// SPDX-License-Identifier: MIT
// Etapa H: comprobaciones del volteo (doble cara).
#include <doctest.h>

#include "calib/DoubleSide.h"

#include <cmath>

using namespace adza;
using namespace adza::calib;

namespace {
board::BoardSetup board60x40(board::FlipAxis axis)
{
    board::BoardSetup b;
    b.sides = board::Sides::Double;
    b.flipAxis = axis;
    b.stockWidth = 60;
    b.stockHeight = 40;
    b.stockOrigin = {10, 5};
    b.stockDefined = true;
    return b;
}

std::vector<FiducialMeasurement> measure(const std::vector<geo::Point> &nominal, const Rigid2D &t, double noise = 0)
{
    std::vector<FiducialMeasurement> m;
    int k = 0;
    for (const auto &p : nominal) {
        const auto q = t.apply(p);
        m.push_back({true, q.x + noise * ((k % 2) ? 1 : -1), q.y - noise * ((k % 3) ? 1 : -1), true, 3.0});
        ++k;
    }
    return m;
}
} // namespace

TEST_CASE("Doble cara: patrón de fiduciales asimétrico y textos del volteo")
{
    const auto b = board60x40(board::FlipAxis::AroundY);
    board::FiducialSet f;
    f.positions = board::suggestFiducials(b, 4, 3.0);
    REQUIRE(f.positions.size() == 4);
    CHECK_FALSE(fiducialPatternSymmetric(f, b));   // el cuarto va desplazado
    f.positions = board::suggestFiducials(b, 3, 3.0);
    CHECK_FALSE(fiducialPatternSymmetric(f, b));
    // Cuatro esquinas exactas: simétrico
    const auto s = b.stockRect();
    f.positions = {{s.minX + 3, s.minY + 3}, {s.maxX - 3, s.minY + 3}, {s.minX + 3, s.maxY - 3}, {s.maxX - 3, s.maxY - 3}};
    CHECK(fiducialPatternSymmetric(f, b));
    CHECK(flipInstructions(board::FlipAxis::AroundY).find("IZQUIERDO") != std::string::npos);
    CHECK(flipInstructions(board::FlipAxis::AroundX).find("ATRÁS") != std::string::npos);
}

TEST_CASE("Doble cara: comprobación de los fiduciales medidos tras el volteo")
{
    for (auto axis : {board::FlipAxis::AroundY, board::FlipAxis::AroundX}) {
        const auto b = board60x40(axis);
        board::FiducialSet f;
        f.kind = board::FiducialKind::Wide;
        f.positions = board::suggestFiducials(b, 4, 3.0);
        const auto nominal = nominalFiducials(f, b, board::MachiningSide::Bottom);
        Rigid2D real;
        real.angleRad = 0.4 * 3.14159265 / 180;
        real.tx = 0.35;
        real.ty = -0.2;

        // Volteo correcto, placa algo girada y desplazada
        auto c = checkFlip(f, b, measure(nominal, real, 0.01));
        CHECK(c.measured == 4);
        CHECK(c.ok());
        CHECK_FALSE(c.wrongAxisSuspected);
        CHECK(c.fit.t.angleDeg() == doctest::Approx(0.4).epsilon(0.05));
        CHECK(c.fit.maxResidual < 0.05);

        // Volteo sobre el otro eje: se detecta (crítico)
        board::BoardSetup other = b;
        other.flipAxis = axis == board::FlipAxis::AroundY ? board::FlipAxis::AroundX : board::FlipAxis::AroundY;
        c = checkFlip(f, b, measure(nominalFiducials(f, other, board::MachiningSide::Bottom), real));
        CHECK(c.wrongAxisSuspected);
        CHECK_FALSE(c.ok());
        bool critical = false;
        for (const auto &n : c.notices)
            critical = critical || n.level == NoticeLevel::Critical;
        CHECK(critical);

        // Un fiducial mal medido
        auto m = measure(nominal, real);
        m[2].x += 1.0;
        c = checkFlip(f, b, m);
        CHECK_FALSE(c.ok());

        // Solo dos: vale, con aviso informativo
        m = measure(nominal, real);
        m[2].measured = m[3].measured = false;
        c = checkFlip(f, b, m);
        CHECK(c.ok());
        CHECK(c.measured == 2);

        // Uno: no basta
        m[1].measured = false;
        CHECK_FALSE(checkFlip(f, b, m).ok());
    }
}

TEST_CASE("Doble cara: avisos al planificar el trabajo")
{
    const auto b = board60x40(board::FlipAxis::AroundY);
    board::FiducialSet f;
    f.positions = board::suggestFiducials(b, 4, 3.0);
    DoubleSidePlan p;
    p.doubleSided = true;
    p.hasTopWork = p.hasBottomWork = true;
    p.fiducialCount = 4;
    p.fiducialsDrilledFromTop = true;
    p.align = AlignMethod::Fiducials;
    p.shareAlignment = false;   // fiduciales medidos desde abajo
    auto n = doubleSideNotices(p, f, b);
    REQUIRE(n.size() == 1);   // solo el aviso informativo del volteo
    CHECK(n[0].level == NoticeLevel::Info);
    p.fiducialsDrilledFromTop = false;
    p.align = AlignMethod::None;
    n = doubleSideNotices(p, f, b);
    CHECK(n.size() == 3);
    // Soportes fijos (alineación compartida): sin fiduciales no hay avisos, solo la información del volteo
    p.shareAlignment = true;
    n = doubleSideNotices(p, f, b);
    REQUIRE(n.size() == 1);
    CHECK(n[0].title == "Doble cara con soportes fijos");
    // Por bordes medidos también abajo: no hacen falta fiduciales
    p.shareAlignment = false;
    p.align = AlignMethod::Edges;
    CHECK(doubleSideNotices(p, f, b).size() == 1);
    p.doubleSided = false;
    CHECK(doubleSideNotices(p, f, b).empty());
}
