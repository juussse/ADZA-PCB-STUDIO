// SPDX-License-Identifier: MIT
#include "Tool.h"

#include "../machine/MachineProfile.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>

namespace adza::tools {

namespace {
constexpr double kPi = 3.14159265358979323846;
bool positive(double v) { return std::isfinite(v) && v > 0; }
std::string fmt(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3g", v);
    return b;
}
} // namespace

double Tool::effectiveWidthAt(double depth) const
{
    depth = std::max(0.0, depth);
    switch (type) {
    case ToolType::VBit: {
        const double half = angleDeg * kPi / 360.0;
        const double w = tipDiameter + 2.0 * depth * std::tan(half);
        return std::min(w, diameter);
    }
    case ToolType::EndMill:
    case ToolType::Drill:
        return diameter;
    case ToolType::Laser:
        return tipDiameter;
    }
    return diameter;
}

double Tool::depthForWidth(double width) const
{
    if (type != ToolType::VBit)
        return -1;
    const double half = angleDeg * kPi / 360.0;
    if (width < tipDiameter - 1e-12 || width > diameter + 1e-12 || std::tan(half) <= 0)
        return -1;
    return (width - tipDiameter) / (2.0 * std::tan(half));
}

Diagnostics validate(const Tool &t, const machine::MachineProfile *m)
{
    Diagnostics d;
    auto err = [&](const std::string &s) { d.push_back({Severity::Error, 0, s}); };
    auto warn = [&](const std::string &s) { d.push_back({Severity::Warning, 0, s}); };

    if (t.name.empty())
        err("La herramienta necesita un nombre");
    if (t.id.empty())
        err("La herramienta no tiene identificador");

    switch (t.type) {
    case ToolType::VBit:
        if (!positive(t.diameter))
            err("Diámetro del vástago no válido");
        if (t.tipDiameter < 0)
            err("El diámetro de la punta no puede ser negativo");
        if (t.tipDiameter >= t.diameter)
            err("La punta debe ser menor que el diámetro del vástago");
        if (!(t.angleDeg >= 5 && t.angleDeg <= 150))
            err("Ángulo de la fresa en V fuera de rango (5°–150°)");
        if (t.tipDiameter == 0)
            warn("Punta de 0 mm: el ancho real dependerá mucho de la profundidad; mida la punta si es posible");
        break;
    case ToolType::EndMill:
    case ToolType::Drill:
        if (!positive(t.diameter))
            err("Diámetro no válido");
        break;
    case ToolType::Laser:
        if (!positive(t.tipDiameter))
            err("El láser necesita el diámetro del punto");
        if (!(t.laserPower > 0 && t.laserPower <= 100))
            err("Potencia del láser fuera de rango (1–100 %)");
        if (t.laserPasses < 1)
            err("El láser necesita al menos una pasada");
        if (!positive(t.feedXY))
            err("Avance no válido");
        break;
    }

    if (t.isMechanical()) {
        if (!positive(t.feedXY) || !positive(t.feedZ))
            err("Los avances deben ser mayores que cero");
        else if (t.feedZ > t.feedXY)
            warn("El avance de penetración es mayor que el horizontal: suele provocar roturas");
        if (!positive(t.cutDepth))
            err("La profundidad de corte debe ser mayor que cero");
        if (!positive(t.stepDown))
            err("La profundidad por pasada debe ser mayor que cero");
        else if (t.stepDown > t.cutDepth + 1e-12)
            warn("La profundidad por pasada supera la profundidad total (se hará una sola pasada)");
        if (positive(t.fluteLength) && t.cutDepth > t.fluteLength)
            err("La profundidad de corte supera la longitud útil de la herramienta");
        if (!positive(t.spindleRpm))
            err("Velocidad del husillo no válida");
        if (t.type != ToolType::Drill && positive(t.diameter) && t.stepDown > t.diameter)
            warn("Profundidad por pasada mayor que el diámetro: riesgo de rotura en fresas pequeñas");
        if (t.type == ToolType::VBit && t.effectiveWidthAt(t.cutDepth) >= t.diameter - 1e-9)
            warn("A esa profundidad el corte ya alcanza el diámetro del vástago");
    }
    if (!(t.overlap >= 0 && t.overlap <= 0.9))
        err("Solapamiento fuera de rango (0–90 %)");

    if (m) {
        if (t.feedXY > m->maxFeedXY)
            err("El avance XY (" + fmt(t.feedXY) + ") supera el máximo de la máquina (" + fmt(m->maxFeedXY) + " mm/min)");
        if (t.isMechanical() && t.feedZ > m->maxFeedZ)
            err("El avance Z (" + fmt(t.feedZ) + ") supera el máximo de la máquina (" + fmt(m->maxFeedZ) + " mm/min)");
        if (t.isMechanical() && (t.spindleRpm > m->spindleMaxRpm || t.spindleRpm < m->spindleMinRpm))
            err("Las RPM están fuera del rango del husillo de la máquina");
    }
    return d;
}

std::string newToolId()
{
    static std::mt19937_64 rng{std::random_device{}()};
    char b[17];
    std::snprintf(b, sizeof b, "%016llx", static_cast<unsigned long long>(rng()));
    return b;
}

const char *toolTypeName(ToolType t)
{
    switch (t) {
    case ToolType::VBit: return "Fresa en V";
    case ToolType::EndMill: return "Fresa recta";
    case ToolType::Drill: return "Broca";
    case ToolType::Laser: return "Láser";
    }
    return "?";
}

std::vector<Tool> defaultToolLibrary()
{
    std::vector<Tool> v;
    auto add = [&](Tool t, const char *id) {
        t.id = id; // identificadores fijos para la biblioteca inicial
        v.push_back(t);
    };
    {
        Tool t;
        t.name = "V 30° punta 0.1 mm";
        t.type = ToolType::VBit;
        t.diameter = 3.175;
        t.tipDiameter = 0.1;
        t.angleDeg = 30;
        t.fluteLength = 3;
        t.cutDepth = 0.08;
        t.stepDown = 0.08;
        t.feedXY = 150;
        t.feedZ = 50;
        t.spindleRpm = 10000;
        t.notes = "Aislamiento. Valores iniciales: verificar con una prueba.";
        add(t, "v30-0p1");
    }
    {
        Tool t;
        t.name = "V 60° punta 0.2 mm";
        t.type = ToolType::VBit;
        t.diameter = 3.175;
        t.tipDiameter = 0.2;
        t.angleDeg = 60;
        t.fluteLength = 3;
        t.cutDepth = 0.08;
        t.stepDown = 0.08;
        t.feedXY = 150;
        t.feedZ = 50;
        t.spindleRpm = 10000;
        add(t, "v60-0p2");
    }
    {
        Tool t;
        t.name = "Fresa recta 0.8 mm";
        t.type = ToolType::EndMill;
        t.diameter = 0.8;
        t.fluteLength = 3;
        t.cutDepth = 0.1;
        t.stepDown = 0.1;
        t.feedXY = 100;
        t.feedZ = 30;
        t.spindleRpm = 10000;
        t.overlap = 0.4;
        add(t, "em-0p8");
    }
    {
        Tool t;
        t.name = "Fresa recta 2.0 mm (contorno)";
        t.type = ToolType::EndMill;
        t.diameter = 2.0;
        t.fluteLength = 8;
        t.cutDepth = 1.8;
        t.stepDown = 0.4;
        t.feedXY = 150;
        t.feedZ = 40;
        t.spindleRpm = 10000;
        add(t, "em-2p0");
    }
    for (double dia : {0.6, 0.8, 1.0}) {
        Tool t;
        char n[48];
        std::snprintf(n, sizeof n, "Broca %.1f mm", dia);
        t.name = n;
        t.type = ToolType::Drill;
        t.diameter = dia;
        t.fluteLength = 8;
        t.cutDepth = 1.8;
        t.stepDown = 1.8;
        t.feedXY = 300; // solo para desplazamientos entre taladros a la altura segura
        t.feedZ = 40;
        t.spindleRpm = 10000;
        char id[16];
        std::snprintf(id, sizeof id, "dr-%dp%d", static_cast<int>(dia), static_cast<int>(std::round(dia * 10)) % 10);
        add(t, id);
    }
    {
        Tool t;
        t.name = "Láser punto 0.1 mm";
        t.type = ToolType::Laser;
        t.diameter = 0;
        t.tipDiameter = 0.1;
        t.fluteLength = 0;
        t.cutDepth = 0;
        t.stepDown = 0;
        t.feedXY = 300;
        t.feedZ = 0;
        t.spindleRpm = 0;
        t.laserPower = 80;
        t.laserPasses = 2;
        t.notes = "Requiere modo láser de GRBL ($32=1). Medir el punto real con una prueba.";
        add(t, "laser-0p1");
    }
    return v;
}

} // namespace adza::tools
