// SPDX-License-Identifier: MIT
#include "BoardSetup.h"

#include "../machine/MachineProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace adza::board {

namespace {
std::string mm(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.2f", v);
    return b;
}
} // namespace

geo::BBox BoardSetup::stockRect() const
{
    geo::BBox b;
    b.extend(stockOrigin);
    b.extend(geo::Point(stockOrigin.x + stockWidth, stockOrigin.y + stockHeight));
    return b;
}

void BoardSetup::fitStockTo(const geo::BBox &d)
{
    if (!d.valid)
        return;
    stockOrigin = geo::Point(d.minX - margin, d.minY - margin);
    stockWidth = d.width() + 2 * margin;
    stockHeight = d.height() + 2 * margin;
    stockDefined = true;
}

geo::Transform2D BoardSetup::designToWork() const
{
    return geo::Transform2D::translation(-stockOrigin.x, -stockOrigin.y);
}

Diagnostics validate(const BoardSetup &b, const geo::BBox &design, const machine::MachineProfile *m)
{
    Diagnostics d;
    auto err = [&](const std::string &s) { d.push_back({Severity::Error, 0, s}); };
    auto warn = [&](const std::string &s) { d.push_back({Severity::Warning, 0, s}); };

    if (!(b.thickness > 0.1 && b.thickness < 10))
        err("Espesor de la placa fuera de rango (0.1–10 mm)");
    if (!(b.copperThickness > 0 && b.copperThickness < 0.5))
        err("Espesor de cobre fuera de rango");
    if (!(b.stockWidth > 0 && b.stockHeight > 0))
        err("Las dimensiones del material deben ser mayores que cero");
    if (b.margin < 0)
        err("El margen no puede ser negativo");
    if (!b.stockDefined)
        warn("El material bruto no está definido: use «Ajustar al diseño» o introduzca sus medidas");

    if (b.stockDefined && design.valid) {
        const auto s = b.stockRect();
        const bool inside = design.minX >= s.minX - 1e-9 && design.minY >= s.minY - 1e-9
                         && design.maxX <= s.maxX + 1e-9 && design.maxY <= s.maxY + 1e-9;
        if (!inside)
            err("El diseño (" + mm(design.width()) + " × " + mm(design.height())
                + " mm) no cabe dentro del material en la posición actual");
        else {
            const double gap = std::min({design.minX - s.minX, design.minY - s.minY, s.maxX - design.maxX,
                                         s.maxY - design.maxY});
            if (gap < 1.0)
                warn("Menos de 1 mm entre el diseño y el borde del material (" + mm(gap)
                     + " mm): el contorneado y la sujeción pueden quedar sin espacio");
        }
    }
    if (m && b.stockDefined) {
        if (b.stockWidth > m->travelX || b.stockHeight > m->travelY)
            err("El material (" + mm(b.stockWidth) + " × " + mm(b.stockHeight)
                + " mm) es mayor que el área útil de la máquina (" + mm(m->travelX) + " × " + mm(m->travelY) + " mm)");
        if (b.thickness >= m->travelZ)
            err("El espesor de la placa supera el recorrido Z");
    }
    if (b.sides == Sides::Double)
        d.push_back({Severity::Info, 0,
                     "Doble cara: el registro entre caras (fiduciales) se configura en Dispositivo → Calibración (Etapas F y H)"});
    return d;
}

const char *sidesName(Sides s)
{
    return s == Sides::Double ? "Doble cara" : "Una cara";
}

const char *copperSideName(CopperSide s)
{
    return s == CopperSide::Top ? "Superior" : "Inferior";
}

} // namespace adza::board
