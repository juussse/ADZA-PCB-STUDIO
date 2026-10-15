// SPDX-License-Identifier: MIT
#include "DoubleSide.h"

#include <cmath>
#include <cstdio>

namespace adza::calib {

namespace {
std::string mm(double v, int d = 2)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", d, v);
    std::string s(b);
    for (auto &c : s)
        if (c == '.')
            c = ',';
    return s;
}
} // namespace

std::string flipAxisName(board::FlipAxis axis)
{
    return axis == board::FlipAxis::AroundY ? "de izquierda a derecha (eje Y)" : "de delante atrás (eje X)";
}

std::string flipInstructions(board::FlipAxis axis)
{
    if (axis == board::FlipAxis::AroundY)
        return "Voltee la placa como una página de un libro: el borde IZQUIERDO pasa a la DERECHA. El borde de delante "
               "sigue delante y el de atrás sigue atrás. Vuelva a colocarla en el mismo hueco, contra los mismos topes: "
               "la esquina inferior izquierda del material vuelve a ser X0 Y0.";
    return "Voltee la placa hacia usted, como al pasar la hoja de un bloc: el borde de ATRÁS pasa DELANTE. El borde "
           "izquierdo sigue a la izquierda. Vuelva a colocarla en el mismo hueco, contra los mismos topes: la esquina "
           "inferior izquierda del material vuelve a ser X0 Y0.";
}

bool fiducialPatternSymmetric(const board::FiducialSet &f, const board::BoardSetup &b, double tol)
{
    if (f.positions.size() < 2)
        return false;
    const geo::BBox s = b.stockRect();
    const double cx = (s.minX + s.maxX) / 2, cy = (s.minY + s.maxY) / 2;
    for (const auto &p : f.positions) {
        const geo::Point r(2 * cx - p.x, 2 * cy - p.y);
        bool found = false;
        for (const auto &q : f.positions)
            found = found || std::hypot(q.x - r.x, q.y - r.y) <= tol;
        if (!found)
            return false;
    }
    return true;
}

bool FlipCheck::ok() const
{
    if (!fit.ok || measured < 2)
        return false;
    for (const auto &n : notices)
        if (n.level == NoticeLevel::Critical)
            return false;
    return true;
}

FlipCheck checkFlip(const board::FiducialSet &f, const board::BoardSetup &b, const std::vector<FiducialMeasurement> &m)
{
    FlipCheck c;
    c.symmetricPattern = fiducialPatternSymmetric(f, b);
    const auto nominal = nominalFiducials(f, b, board::MachiningSide::Bottom);
    board::BoardSetup other = b;
    other.flipAxis = b.flipAxis == board::FlipAxis::AroundY ? board::FlipAxis::AroundX : board::FlipAxis::AroundY;
    const auto nominalOther = nominalFiducials(f, other, board::MachiningSide::Bottom);
    std::vector<geo::Point> n, n2, r;
    for (size_t i = 0; i < nominal.size() && i < m.size(); ++i)
        if (m[i].measured) {
            n.push_back(nominal[i]);
            n2.push_back(nominalOther[i]);
            r.push_back({m[i].x, m[i].y});
        }
    c.measured = static_cast<int>(r.size());
    auto add = [&](NoticeLevel l, const std::string &t, const std::string &x) { c.notices.push_back({l, t, x}); };
    if (c.measured < 2) {
        add(NoticeLevel::Warning, "Faltan fiduciales",
            "Mida al menos 2 fiduciales desde la cara inferior (mejor 3 o 4) para alinear esa cara con la superior.");
        return c;
    }
    c.fit = fitRigid(n, r);
    c.otherAxisFit = fitRigid(n2, r);
    c.offset = std::hypot(c.fit.t.tx, c.fit.t.ty);
    const bool fine = f.kind == board::FiducialKind::Fine;
    const double lim = fine ? 0.25 : 0.08;
    // Volteo sobre el otro eje = volteo correcto + giro de 180°: el ajuste rígido sale girado ~180°
    if (c.fit.ok && std::fabs(c.fit.t.angleDeg()) > 45.0) {
        c.wrongAxisSuspected = true;
        add(NoticeLevel::Critical, "La placa parece volteada sobre el otro eje",
            "Los fiduciales medidos están girados " + mm(c.fit.t.angleDeg(), 0) + "° respecto a lo previsto: la placa se "
                "volteó " + flipAxisName(other.flipAxis) + " en lugar de " + flipAxisName(b.flipAxis) +
                " (o los fiduciales se midieron en otro orden). Dé la vuelta a la placa como indica el dibujo y vuelva "
                "a medir.");
    } else if (c.measured >= 3 && c.fit.maxResidual > lim) {
        add(c.fit.maxResidual > 0.5 ? NoticeLevel::Critical : NoticeLevel::Warning, "Los fiduciales no casan",
            "Un fiducial queda a " + mm(c.fit.maxResidual) + " mm de donde lo predice el ajuste (límite " + mm(lim) +
                " mm). Vuelva a medirlo; si el error sigue, compruebe el orden de los fiduciales y el volteo.");
    }
    if (c.offset > 3.0)
        add(NoticeLevel::Warning, "Desplazamiento grande",
            "La placa está " + mm(c.offset, 1) + " mm desplazada respecto a lo previsto. Se corrige, pero compruebe que "
            "está contra los mismos topes y que el cero X0 Y0 no cambió.");
    if (!c.wrongAxisSuspected && std::fabs(c.fit.t.angleDeg()) > 2.0)
        add(NoticeLevel::Warning, "Placa girada",
            "La placa está girada " + mm(c.fit.t.angleDeg(), 2) + "°. Se corrige, pero revise la sujeción.");
    if (c.measured == 2)
        add(NoticeLevel::Info, "Solo 2 fiduciales",
            "Con 2 fiduciales el ajuste no se puede comprobar ni detectar un volteo equivocado. Mida un tercero si puede.");
    if (c.symmetricPattern)
        add(NoticeLevel::Warning, "Patrón de fiduciales simétrico",
            "Los fiduciales coinciden consigo mismos al girar la placa 180°: un volteo sobre el eje equivocado no se "
            "puede detectar. Compruebe a ojo el dibujo del volteo antes de seguir.");
    return c;
}

std::vector<Notice> doubleSideNotices(const DoubleSidePlan &p, const board::FiducialSet &f, const board::BoardSetup &b)
{
    std::vector<Notice> out;
    if (!p.doubleSided || !p.hasBottomWork)
        return out;
    auto add = [&](NoticeLevel l, const std::string &t, const std::string &x) { out.push_back({l, t, x}); };
    if (p.shareAlignment) {
        // Soportes fijos: agujeros de sujeción simétricos; al voltear, la placa vuelve a la misma posición
        add(NoticeLevel::Info, "Doble cara con soportes fijos",
            "Al terminar la cara superior se pedirá voltear la placa " + flipAxisName(b.flipAxis) +
                " sobre los mismos soportes. La cara inferior usa el giro y el desplazamiento medidos en la superior "
                "(si los hay). Como los agujeros de sujeción son simétricos, la placa también entraría volteada sobre "
                "el otro eje: marque una esquina antes de voltear para comprobarlo.");
        return out;
    }
    add(NoticeLevel::Info, "Doble cara: volteo guiado",
        "Al terminar la cara superior se pedirá voltear la placa " + flipAxisName(b.flipAxis) +
            ", medir los fiduciales desde la cara inferior y fijar de nuevo el cero Z. El G-code de la cara inferior se "
            "vuelve a generar con esa alineación antes de seguir.");
    if (p.align == AlignMethod::Edges)
        return out;   // se miden los bordes también abajo: no hacen falta fiduciales
    if (p.fiducialCount < board::kMinFiducials)
        add(NoticeLevel::Warning, "Doble cara sin fiduciales",
            "No hay 3 o 4 fiduciales definidos: la cara inferior solo quedará alineada si la placa vuelve exactamente al "
            "mismo sitio (soportes fijos). Defínalos en Dispositivo → Calibración → Fiduciales o active «alineación "
            "compartida» si usa soportes fijos.");
    else if (p.hasTopWork && !p.fiducialsDrilledFromTop)
        add(NoticeLevel::Warning, "Los fiduciales no se taladran",
            "No hay una operación «Fiduciales» en la cara superior: los agujeros no existirán al voltear. Añádala en "
            "Operaciones (o use el asistente de doble cara).");
    else if (!p.fiducialsBeforeFlip)
        add(NoticeLevel::Warning, "Fiduciales después del volteo",
            "La operación de fiduciales va después de alguna operación de la cara inferior: muévala antes.");
    if (p.align == AlignMethod::None)
        add(NoticeLevel::Warning, "Alineación desactivada",
            "Con la alineación en «Sin alineación» la medición de los fiduciales tras el volteo no se aplicará. Elija "
            "«Por agujeros fiduciales» en Dispositivo → Correcciones.");
    if (fiducialPatternSymmetric(f, b))
        add(NoticeLevel::Warning, "Patrón de fiduciales simétrico",
            "Con este patrón no se puede detectar un volteo sobre el eje equivocado. Use «Sugerir» para un patrón "
            "asimétrico.");
    return out;
}

} // namespace adza::calib
