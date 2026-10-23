// SPDX-License-Identifier: MIT
#include "WorkMaterial.h"

#include "../machine/MachineProfile.h"

#include <cstring>
#include <string>

namespace adza::board {

namespace {
std::string mm(double v)
{
    std::string s = std::to_string(v);
    s.erase(s.find_last_not_of('0') + 1);
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    return s;
}
} // namespace

ProbeUse probesFor(MaterialType t)
{
    ProbeUse p;
    p.probe3d = true;
    p.continuity = t == MaterialType::Metal;
    return p;
}

Diagnostics validate(const WorkMaterial &m, const machine::MachineProfile *machine)
{
    Diagnostics d;
    if (m.width <= 0 || m.height <= 0 || m.thickness <= 0) {
        d.push_back({Severity::Error, 0, "El material necesita ancho, largo y altura mayores que cero"});
        return d;
    }
    if (!machine)
        return d;
    if (m.width > machine->travelX + 1e-9 || m.height > machine->travelY + 1e-9)
        d.push_back({Severity::Warning, 0,
                     "El material (" + mm(m.width) + " × " + mm(m.height) + " mm) es mayor que el recorrido de la máquina ("
                         + mm(machine->travelX) + " × " + mm(machine->travelY) + " mm): no se podrá mecanizar entero sin moverlo"});
    // Hace falta sitio para la herramienta por encima del material
    if (m.thickness >= machine->travelZ)
        d.push_back({Severity::Error, 0,
                     "La altura del material (" + mm(m.thickness) + " mm) no deja sitio en Z: el recorrido de la máquina es de "
                         + mm(machine->travelZ) + " mm"});
    else if (m.thickness > machine->travelZ * 0.6)
        d.push_back({Severity::Warning, 0,
                     "Material alto (" + mm(m.thickness) + " mm de " + mm(machine->travelZ)
                         + " mm de recorrido en Z): compruebe que la herramienta y la sujeción caben por encima"});
    return d;
}

Rgb materialSurfaceColor(MaterialType t)
{
    switch (t) {
    case MaterialType::Wood: return {214, 172, 118};
    case MaterialType::Metal: return {196, 202, 210};
    case MaterialType::Plastic: return {168, 210, 236};
    case MaterialType::Other: break;
    }
    return {196, 196, 196};
}

Rgb materialDeepColor(MaterialType t)
{
    switch (t) {
    case MaterialType::Wood: return {150, 104, 58};
    case MaterialType::Metal: return {120, 128, 140};
    case MaterialType::Plastic: return {96, 148, 186};
    case MaterialType::Other: break;
    }
    return {120, 120, 120};
}

const char *workModeName(WorkMode m)
{
    return m == WorkMode::Standard ? "Sender estándar" : "PCB";
}

const char *materialTypeName(MaterialType t)
{
    switch (t) {
    case MaterialType::Wood: return "Madera";
    case MaterialType::Metal: return "Metal";
    case MaterialType::Plastic: return "Plástico / acrílico";
    case MaterialType::Other: return "Otro";
    }
    return "Otro";
}

const char *materialTypeKey(MaterialType t)
{
    switch (t) {
    case MaterialType::Wood: return "wood";
    case MaterialType::Metal: return "metal";
    case MaterialType::Plastic: return "plastic";
    case MaterialType::Other: return "other";
    }
    return "other";
}

MaterialType materialTypeFromKey(const char *key)
{
    if (!key)
        return MaterialType::Wood;
    for (MaterialType t : {MaterialType::Wood, MaterialType::Metal, MaterialType::Plastic, MaterialType::Other})
        if (std::strcmp(key, materialTypeKey(t)) == 0)
            return t;
    return MaterialType::Wood;
}

} // namespace adza::board
