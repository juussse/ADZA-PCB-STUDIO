// SPDX-License-Identifier: MIT
// Máquina CNC virtual con GRBL 1.1 simplificado y una placa «real».
//
// Sirve para ensayar sin la máquina (y para las pruebas automáticas) las
// rutinas de calibración y el cambio de herramienta: responde como GRBL a
// G0/G1, $J=, G38.2/G38.3, G10 L20, $X, ? y $#, con choques y sondas.
//
// La placa real no coincide con la nominal: puede estar desplazada y girada,
// inclinada y ondulada, y tener agujeros (fiduciales). Así las rutinas
// tienen algo que medir y corregir.
//
// Coordenadas: las de máquina (MPos). La posición de trabajo es MPos − WCO.
// La «punta» es el extremo de la herramienta o el punto más bajo de la bola
// de la sonda 3D; MPos.z = punta + longitud de la herramienta.
#pragma once

#include <string>
#include <vector>

namespace adza::sim {

struct VirtualHole {
    double u = 0, v = 0;        ///< centro en coordenadas de la placa (mm desde su esquina inferior izquierda)
    double diameter = 1;
};

/// La placa tal como está en la máquina.
struct VirtualWorld {
    double width = 100, height = 70, thickness = 1.6;
    /// Esquina inferior izquierda de la placa en coordenadas de máquina y giro (grados, antihorario).
    double cornerX = 0, cornerY = 0, angleDeg = 0;
    /// Z de máquina de la superficie del cobre en la esquina (con la herramienta de referencia).
    double surfaceZ = -50;
    double tiltX = 0, tiltY = 0;            ///< pendiente (mm por mm)
    double waveAmplitude = 0, wavePeriod = 40;
    bool copperOnTop = true;
    std::vector<VirtualHole> holes;
};

enum class VirtualProbe {
    Tool,          ///< herramienta de corte con la pinza de continuidad (dispara al tocar el cobre)
    Continuity,    ///< igual que Tool (sonda de continuidad)
    Ball3D,        ///< sonda 3D: bola que dispara al tocar cualquier cosa
};

class VirtualCnc {
public:
    explicit VirtualCnc(const VirtualWorld &w = {});

    void setWorld(const VirtualWorld &w) { world_ = w; }
    const VirtualWorld &world() const { return world_; }

    /// Ejecuta una línea y devuelve la respuesta de GRBL ("ok", "[PRB:…]\nok",
    /// "error:N (…)", "ALARM:5 (…)"). `ok` = sin error ni alarma.
    std::string execute(const std::string &line, bool &ok);

    // Estado
    double mx() const { return mx_; }
    double my() const { return my_; }
    double mz() const { return mz_; }
    double wcoX() const { return wx_; }
    double wcoY() const { return wy_; }
    double wcoZ() const { return wz_; }
    bool alarm() const { return alarm_; }
    void clearAlarm() { alarm_ = false; }
    void setMachinePosition(double x, double y, double z) { mx_ = x, my_ = y, mz_ = z; }
    void setWorkOffset(double x, double y, double z) { wx_ = x, wy_ = y, wz_ = z; }

    /// Herramienta montada: longitud adicional respecto a la de referencia (mm,
    /// positiva = más larga) y tipo de palpador.
    void setTool(VirtualProbe p, double ballRadius, double extraLength);
    double toolExtraLength() const { return extra_; }
    VirtualProbe probeKind() const { return probe_; }
    double ballRadius() const { return radius_; }
    void setContactPlate(double t) { plate_ = t; }
    /// Sonda 3D descentrada: el centro de la bola está en husillo + (dx, dy) (como una real con
    /// el palpador algo doblado o mal centrado en la pinza). 0 = centrada.
    void setProbeOffset(double dx, double dy) { pox_ = dx, poy_ = dy; }
    /// Husillo (o láser) encendido con la herramienta de corte: los movimientos
    /// atraviesan el material (se corta; no se simula el arranque).
    bool spindleOn() const { return spindle_; }

    /// Z de máquina del cobre en (x, y) de máquina (sin mirar agujeros ni bordes).
    double copperZ(double x, double y) const;
    /// ¿Hay placa (y no agujero) en ese punto de máquina?
    bool boardAt(double x, double y) const;
    /// Z de máquina de la punta.
    double tipZ() const { return mz_ - extra_; }
    /// Distancia vertical de la punta a lo que tiene debajo (cobre o base).
    double tipGap() const;
    /// Z de máquina a la que la punta tocaría la superficie bajo ella (MPos.z).
    double contactMachineZ() const;

    /// Último movimiento de la última orden (para que el enlace simulado lo reproduzca en el
    /// tiempo): de dónde a dónde (máquina), a qué avance (mm/min; 0 en un G0) y si fue rápido.
    struct Motion {
        bool moved = false;
        double from[3] = {0, 0, 0}, to[3] = {0, 0, 0};
        double feed = 0;
        bool rapid = false;
        bool probe = false;   ///< G38.x
    };
    const Motion &lastMotion() const { return motion_last_; }

    /// Coordenadas de placa (u, v) ↔ máquina.
    void boardToMachine(double u, double v, double &x, double &y) const;
    void machineToBoard(double x, double y, double &u, double &v) const;

private:
    struct Words;
    /// Distancia libre entre la herramienta (punta o bola) en la posición de
    /// máquina dada y lo sólido; ≤ 0 = toca. `forProbe`: con la placa de contacto.
    double clearance(double x, double y, double z, bool forProbe) const;
    /// Mueve en línea recta hasta el destino o hasta el primer contacto.
    /// Devuelve true si hubo contacto.
    bool travel(double x, double y, double z, bool forProbe);
    /// ¿El contacto actual es con el cobre (dispara la continuidad)?
    bool touchingCopper() const;

    VirtualWorld world_;
    double mx_ = 0, my_ = 0, mz_ = -40;
    double wx_ = 0, wy_ = 0, wz_ = -50;
    double extra_ = 0, radius_ = 0, plate_ = 0;
    double pox_ = 0, poy_ = 0;   ///< desfase XY de la sonda 3D
    VirtualProbe probe_ = VirtualProbe::Tool;
    bool relative_ = false, alarm_ = false;
    bool spindle_ = false;   ///< husillo en marcha: la herramienta corta (sin choques)
    int motion_ = 0;    ///< 0 = G0, 1 = G1
    double feed_ = 0;   ///< F modal (mm/min)
    Motion motion_last_;
    void beginMotion();
    void endMotion(double feed, bool rapid, bool probe);
};

} // namespace adza::sim
