// SPDX-License-Identifier: MIT
#include "MachineProfile.h"

#include <cmath>

namespace adza::machine {

namespace {
bool positive(double v) { return std::isfinite(v) && v > 0; }
}

Diagnostics validate(const MachineProfile &p)
{
    Diagnostics d;
    auto err = [&](const std::string &m) { d.push_back({Severity::Error, 0, m}); };
    auto warn = [&](const std::string &m) { d.push_back({Severity::Warning, 0, m}); };

    if (p.name.empty())
        err("El perfil necesita un nombre");
    if (!positive(p.travelX) || !positive(p.travelY) || !positive(p.travelZ))
        err("El recorrido X, Y y Z debe ser mayor que cero");
    if (p.travelX > 5000 || p.travelY > 5000 || p.travelZ > 1000)
        warn("Recorrido inusualmente grande: compruebe que está en milímetros");
    if (!positive(p.maxFeedXY) || !positive(p.maxFeedZ))
        err("Los avances máximos deben ser mayores que cero");
    if (p.spindleMaxRpm <= 0 || p.spindleMinRpm < 0 || p.spindleMinRpm >= p.spindleMaxRpm)
        err("Rango de velocidad del husillo no válido");
    if (p.baudRate <= 0)
        err("Velocidad de comunicación no válida");
    if (!positive(p.safeZ))
        err("La altura segura debe ser mayor que cero");
    else if (p.safeZ > p.travelZ)
        err("La altura segura supera el recorrido Z");

    if (!positive(p.accelXY) || !positive(p.accelZ))
        err("Las aceleraciones deben ser mayores que cero");
    if (!positive(p.junctionDeviation) || p.junctionDeviation > 1)
        err("Desviación de unión ($11) no válida");
    if (!positive(p.toolChangeZ))
        err("La altura de cambio de herramienta debe ser mayor que cero");
    else if (p.toolChangeZ < p.safeZ)
        err("La altura de cambio de herramienta es menor que la altura segura");
    else if (p.toolChangeZ > p.travelZ)
        err("La altura de cambio de herramienta supera el recorrido Z");
    if (!std::isfinite(p.spindleSpinup) || p.spindleSpinup < 0 || p.spindleSpinup > 60)
        err("Espera de arranque del husillo no válida (0–60 s)");
    if (!positive(p.laserMaxS))
        err("El valor S máximo del láser debe ser mayor que cero");
    if (!std::isfinite(p.laserPointerS) || p.laserPointerS < 0 || p.laserPointerS > p.effectiveLaserMaxS())
        err("El S del puntero láser debe estar entre 0 y el S máximo del láser");

    if (p.activeProbe >= static_cast<int>(p.probes.size()))
        err("La sonda activa no existe");
    for (size_t i = 0; i < p.probes.size(); ++i) {
        const auto &s = p.probes[i];
        const std::string who = "Sonda '" + (s.name.empty() ? std::to_string(i + 1) : s.name) + "': ";
        if (s.name.empty())
            warn(who + "sin nombre");
        if (!positive(s.seekFeed) || !positive(s.latchFeed))
            err(who + "los avances de búsqueda deben ser mayores que cero");
        else if (s.latchFeed > s.seekFeed)
            warn(who + "el avance lento es mayor que el de búsqueda");
        if (!positive(s.maxTravel))
            err(who + "el recorrido máximo de búsqueda debe ser mayor que cero");
        else if (s.maxTravel > p.travelZ)
            warn(who + "el recorrido de búsqueda supera el recorrido Z de la máquina");
        if (s.retract < 0)
            err(who + "el retroceso no puede ser negativo");
        if (s.type == ProbeType::Mechanical3D && !positive(s.tipDiameter))
            err(who + "una sonda 3D necesita el diámetro de la punta para medir en XY");
        if (s.tipDiameter < 0 || s.plateThickness < 0)
            err(who + "diámetro o espesor negativos");
        if (s.repeatability <= 0)
            d.push_back({Severity::Info, 0,
                         who + "repetibilidad no medida: la incertidumbre de calibración no podrá estimarse"});
    }
    return d;
}

ProbeConfig defaultContinuityProbe()
{
    ProbeConfig s;
    s.name = "Continuidad (pinza + cobre)";
    s.type = ProbeType::Continuity;
    s.tipDiameter = 0.0;
    s.plateThickness = 0.0;
    s.seekFeed = 100.0;
    s.latchFeed = 20.0;
    s.maxTravel = 10.0;
    s.retract = 1.0;
    return s;
}

ProbeConfig default3DProbe()
{
    ProbeConfig s;
    s.name = "Sonda 3D mecánica";
    s.type = ProbeType::Mechanical3D;
    s.tipDiameter = 2.0;
    s.seekFeed = 100.0;
    s.latchFeed = 20.0;
    s.maxTravel = 10.0;
    s.retract = 1.0;
    return s;
}

MachineProfile genmitsu3020ProMaxV2()
{
    MachineProfile p;
    p.name = "Genmitsu 3020-PRO MAX V2";
    p.model = "SainSmart Genmitsu 3020-PRO MAX V2";
    p.controller = ControllerType::Grbl11;
    p.firmwareNotes = "GRBL 1.1h (32 bits). Avances y RPM: valores conservadores; verificar con $110-$112 y $30.";
    p.travelX = 300.0;
    p.travelY = 200.0;
    p.travelZ = 180.0;
    p.homingAvailable = false;   // a confirmar por el usuario ($22)
    p.maxFeedXY = 1000.0;
    p.maxFeedZ = 300.0;
    p.spindleMinRpm = 0.0;
    p.spindleMaxRpm = 10000.0;
    p.baudRate = 115200;
    p.safeZ = 5.0;
    p.probes = {defaultContinuityProbe(), default3DProbe()};
    p.activeProbe = 0;
    return p;
}

const char *controllerName(ControllerType c)
{
    switch (c) {
    case ControllerType::Grbl11: return "GRBL 1.1";
    }
    return "?";
}

const char *probeTypeName(ProbeType t)
{
    switch (t) {
    case ProbeType::Continuity: return "Continuidad eléctrica";
    case ProbeType::Mechanical3D: return "3D mecánica";
    }
    return "?";
}

} // namespace adza::machine
