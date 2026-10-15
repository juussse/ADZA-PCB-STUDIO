// SPDX-License-Identifier: MIT
// Emulador de GRBL 1.1h por bytes, sobre la máquina virtual (sim::VirtualCnc).
//
// Recibe exactamente lo que se mandaría por el puerto serie y contesta como
// GRBL: saludo al arrancar o reiniciar, «ok» / «error:N» / «ALARM:N»,
// informes de estado «<…>», [PRB:…], $$, $#, $G, $I, $X, $H, órdenes de tiempo
// real (? ! ~ Ctrl-X, cancelar movimiento manual, ajustes de avance y husillo).
//
// Modela lo que importa para el enlace serie: búfer de recepción de 128 bytes
// (si se desborda, se pierden datos y queda marcado), planificador de 15
// bloques («ok» al planificar, no al terminar), órdenes que esperan a que el
// planificador se vacíe (sonda, G10, M3/M5, G4, $…), duración de cada
// movimiento según el avance, retención de avance con frenado, reinicio
// durante un movimiento (ALARM:3) y límites por software ($20).
//
// Sirve para las pruebas del enlace y como «Emulador GRBL» en la aplicación
// (ensayar la conexión sin la máquina). No es la máquina real.
#pragma once

#include "../machine/MachineProfile.h"
#include "../sim/VirtualCnc.h"
#include "GrblProtocol.h"

#include <deque>
#include <map>
#include <string>

namespace adza::grbl {

class Emulator {
public:
    explicit Emulator(const machine::MachineProfile &profile = machine::genmitsu3020ProMaxV2(),
                      const sim::VirtualCnc &cnc = sim::VirtualCnc());

    /// Arranque (como al abrir el puerto en una placa que se reinicia): saludo.
    void powerOn();
    /// Bytes que llegan del ordenador.
    void receive(const std::string &bytes);
    /// Avanza el tiempo simulado (segundos).
    void advance(double seconds);
    /// Lo que GRBL ha escrito desde la última llamada.
    std::string takeOutput();

    sim::VirtualCnc &cnc() { return cnc_; }
    const sim::VirtualCnc &cnc() const { return cnc_; }
    MachineState state() const;
    /// Posición de máquina en este instante (interpolada si se mueve).
    void machinePosition(double &x, double &y, double &z) const;
    std::map<int, double> &settings() { return settings_; }
    /// Se perdieron bytes por desbordar el búfer de recepción (fallo del emisor).
    bool rxOverflowed() const { return overflow_; }
    int rxUsed() const { return static_cast<int>(rx_.size()); }
    size_t plannerBlocks() const { return blocks_.size(); }
    int feedOverride() const { return ovFeed_; }
    int spindleOverride() const { return ovSpindle_; }
    int rapidOverride() const { return ovRapid_; }
    double spindleSpeed() const { return spindleOn_ ? spindleS_ : 0.0; }
    /// Líneas de G-code (no $) ejecutadas desde el arranque.
    int linesExecuted() const { return executed_; }
    /// Factor de tiempo (2 = el doble de rápido). Solo para ensayos.
    void setTimeScale(double f) { timeScale_ = f > 0 ? f : 1.0; }

private:
    struct Block {
        double start[3], end[3];
        double duration = 0, elapsed = 0;
        bool feedMove = false;    ///< afectado por el ajuste de avance
        bool jog = false;
        bool rapid = false;       ///< afectado por el ajuste de rápidos
        std::string deferredReply; ///< respuesta que se escribe al terminar (sonda, G4, $H)
        bool homing = false;
    };

    void out(const std::string &line) { out_ += line + "\r\n"; }
    void realtime(unsigned char c);
    void pump();
    /// Procesa una línea completa. Devuelve false si debe esperar (planificador lleno u ocupado).
    bool processLine(const std::string &line);
    void systemCommand(const std::string &line);
    void execute(const std::string &line, const std::string &upper);
    void raiseAlarm(int code, bool fromMotion);
    void reset();
    void currentPosition(double p[3]) const;
    std::string statusReport();
    double rateFor(const double from[3], const double to[3], bool rapid, double feed) const;
    bool syncCommand(const std::string &upper) const;
    bool outsideSoftLimits(const double p[3]) const;

    machine::MachineProfile profile_;
    sim::VirtualCnc cnc_;
    std::map<int, double> settings_;
    std::string rx_, out_;
    bool overflow_ = false;
    std::deque<Block> blocks_;
    bool alarm_ = false, checkMode_ = false;
    bool hold_ = false;
    double holdDecel_ = 0;     ///< tiempo que queda de frenado (Hold:1)
    bool spindleOn_ = false;
    double spindleS_ = 0, feed_ = 0;
    int motion_ = 0;           ///< modo de movimiento activo (0 = G0, 1 = G1)
    int ovFeed_ = 100, ovRapid_ = 100, ovSpindle_ = 100;
    int reports_ = 0;
    double lastWco_[3] = {1e9, 1e9, 1e9};
    int lastOv_[3] = {-1, -1, -1};
    int executed_ = 0;
    double timeScale_ = 1.0;
    bool homed_ = false;
};

} // namespace adza::grbl
