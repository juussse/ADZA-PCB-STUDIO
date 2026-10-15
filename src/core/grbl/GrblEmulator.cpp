// SPDX-License-Identifier: MIT
#include "GrblEmulator.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace adza::grbl {

namespace {

constexpr int kPlannerBlocks = 15;
constexpr double kHoldDecel = 0.15;   // s de frenado al pulsar «!»

std::string f3(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.3f", std::fabs(v) < 5e-4 ? 0.0 : v);
    return b;
}

std::string upper(std::string s)
{
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}

/// Valor de la palabra `letter` (la última que aparezca). false si no está.
bool word(const std::string &u, char letter, double &v)
{
    bool found = false;
    for (size_t i = 0; i < u.size(); ++i) {
        if (u[i] != letter)
            continue;
        size_t j = i + 1;
        while (j < u.size() && u[j] == ' ')
            ++j;
        size_t k = j;
        while (k < u.size() && (std::isdigit(static_cast<unsigned char>(u[k])) || u[k] == '.' || u[k] == '-' || u[k] == '+'))
            ++k;
        if (k > j) {
            v = std::atof(u.substr(j, k - j).c_str());
            found = true;
        }
    }
    return found;
}

/// ¿Aparece el código G o M indicado como palabra?
bool hasCode(const std::string &u, char letter, double code)
{
    for (size_t i = 0; i < u.size(); ++i) {
        if (u[i] != letter)
            continue;
        size_t j = i + 1;
        while (j < u.size() && u[j] == ' ')
            ++j;
        size_t k = j;
        while (k < u.size() && (std::isdigit(static_cast<unsigned char>(u[k])) || u[k] == '.'))
            ++k;
        if (k > j && std::fabs(std::atof(u.substr(j, k - j).c_str()) - code) < 1e-6)
            return true;
    }
    return false;
}

std::vector<std::string> lines(const std::string &s)
{
    std::vector<std::string> out;
    std::istringstream in(s);
    std::string l;
    while (std::getline(in, l)) {
        while (!l.empty() && (l.back() == '\r' || l.back() == ' '))
            l.pop_back();
        if (!l.empty())
            out.push_back(l);
    }
    return out;
}

} // namespace

Emulator::Emulator(const machine::MachineProfile &p, const sim::VirtualCnc &cnc) : profile_(p), cnc_(cnc)
{
    settings_ = {{0, 10},     {1, 25},     {2, 0},      {3, 0},     {4, 0},     {5, 0},       {6, 0},
                 {10, 1},     {11, p.junctionDeviation}, {12, 0.002}, {13, 0},  {20, 0},      {21, 0},
                 {22, p.homingAvailable ? 1.0 : 0.0},     {23, 0},     {24, 25},  {25, 500},    {26, 250},
                 {27, 1},     {30, p.spindleMaxRpm},      {31, p.spindleMinRpm},  {32, 0},
                 {100, 400},  {101, 400},  {102, 400},  {110, p.maxFeedXY}, {111, p.maxFeedXY}, {112, p.maxFeedZ},
                 {120, p.accelXY}, {121, p.accelXY}, {122, p.accelZ},
                 {130, p.travelX}, {131, p.travelY}, {132, p.travelZ}};
}

void Emulator::powerOn()
{
    blocks_.clear();
    rx_.clear();
    hold_ = false;
    alarm_ = settings_[22] > 0.5 && !homed_;
    out(std::string());
    out("Grbl 1.1h ['$' for help]");
    if (alarm_)
        out("[MSG:'$H'|'$X' to unlock]");
}

std::string Emulator::takeOutput()
{
    std::string s;
    s.swap(out_);
    return s;
}

MachineState Emulator::state() const
{
    if (alarm_)
        return MachineState::Alarm;
    if (hold_)
        return MachineState::Hold;
    if (!blocks_.empty())
        return blocks_.front().homing ? MachineState::Home : blocks_.front().jog ? MachineState::Jog : MachineState::Run;
    if (checkMode_)
        return MachineState::Check;
    return MachineState::Idle;
}

void Emulator::currentPosition(double p[3]) const
{
    if (blocks_.empty()) {
        p[0] = cnc_.mx(), p[1] = cnc_.my(), p[2] = cnc_.mz();
        return;
    }
    const Block &b = blocks_.front();
    const double t = b.duration > 0 ? std::clamp(b.elapsed / b.duration, 0.0, 1.0) : 1.0;
    for (int k = 0; k < 3; ++k)
        p[k] = b.start[k] + (b.end[k] - b.start[k]) * t;
}

void Emulator::machinePosition(double &x, double &y, double &z) const
{
    double p[3];
    currentPosition(p);
    x = p[0], y = p[1], z = p[2];
}

void Emulator::receive(const std::string &bytes)
{
    for (char ch : bytes) {
        const auto c = static_cast<unsigned char>(ch);
        if (isRealtime(c)) {
            realtime(c);
            continue;
        }
        if (static_cast<int>(rx_.size()) >= kRxBufferSize) {
            overflow_ = true;   // GRBL pierde el byte: el emisor no respetó el búfer
            continue;
        }
        rx_.push_back(ch);
    }
    pump();
}

void Emulator::realtime(unsigned char c)
{
    switch (c) {
    case '?':
        out(statusReport());
        return;
    case '!':
        if (!blocks_.empty() && !hold_) {
            if (blocks_.front().jog) {
                realtime(kJogCancel);
                return;
            }
            hold_ = true;
            holdDecel_ = kHoldDecel;
        }
        return;
    case '~':
        if (hold_) {
            hold_ = false;
            holdDecel_ = 0;
            pump();
        }
        return;
    case 0x18:
        reset();
        return;
    case kJogCancel: {
        if (blocks_.empty() || !blocks_.front().jog)
            return;
        double p[3];
        currentPosition(p);
        while (!blocks_.empty() && blocks_.front().jog)
            blocks_.pop_front();
        // Los bloques que quedaran detrás parten de aquí
        cnc_.setMachinePosition(p[0], p[1], p[2]);
        return;
    }
    case kFeedOv100: ovFeed_ = 100; return;
    case kFeedOvPlus10: ovFeed_ = std::min(200, ovFeed_ + 10); return;
    case kFeedOvMinus10: ovFeed_ = std::max(10, ovFeed_ - 10); return;
    case kFeedOvPlus1: ovFeed_ = std::min(200, ovFeed_ + 1); return;
    case kFeedOvMinus1: ovFeed_ = std::max(10, ovFeed_ - 1); return;
    case kRapidOv100: ovRapid_ = 100; return;
    case kRapidOv50: ovRapid_ = 50; return;
    case kRapidOv25: ovRapid_ = 25; return;
    case kSpindleOv100: ovSpindle_ = 100; return;
    case kSpindleOvPlus10: ovSpindle_ = std::min(200, ovSpindle_ + 10); return;
    case kSpindleOvMinus10: ovSpindle_ = std::max(10, ovSpindle_ - 10); return;
    case kSpindleOvPlus1: ovSpindle_ = std::min(200, ovSpindle_ + 1); return;
    case kSpindleOvMinus1: ovSpindle_ = std::max(10, ovSpindle_ - 1); return;
    default: return;   // resto: sin efecto en el emulador
    }
}

void Emulator::reset()
{
    double p[3];
    currentPosition(p);
    const bool moving = !blocks_.empty() && !(hold_ && holdDecel_ <= 0);
    blocks_.clear();
    rx_.clear();
    cnc_.setMachinePosition(p[0], p[1], p[2]);
    hold_ = false;
    holdDecel_ = 0;
    spindleOn_ = false;
    ovFeed_ = ovRapid_ = ovSpindle_ = 100;
    if (moving) {
        alarm_ = true;
        out("ALARM:3");
    }
    out(std::string());
    out("Grbl 1.1h ['$' for help]");
    if (alarm_)
        out("[MSG:'$H'|'$X' to unlock]");
}

void Emulator::raiseAlarm(int code, bool)
{
    alarm_ = true;
    blocks_.clear();
    rx_.clear();
    spindleOn_ = false;
    out("ALARM:" + std::to_string(code));
    if (code <= 3)
        out("[MSG:Reset to continue]");
}

bool Emulator::syncCommand(const std::string &u) const
{
    return hasCode(u, 'G', 10) || hasCode(u, 'G', 4) || hasCode(u, 'G', 92) || hasCode(u, 'G', 28)
           || hasCode(u, 'G', 30) || hasCode(u, 'G', 38.2) || hasCode(u, 'G', 38.3) || hasCode(u, 'G', 38.4)
           || hasCode(u, 'G', 38.5) || hasCode(u, 'M', 3) || hasCode(u, 'M', 4) || hasCode(u, 'M', 5)
           || hasCode(u, 'M', 0) || hasCode(u, 'M', 2) || hasCode(u, 'M', 30);
}

void Emulator::pump()
{
    for (;;) {
        // Una sonda, una pausa G4 o la búsqueda de origen en curso bloquean el intérprete
        bool busy = false;
        for (const auto &b : blocks_)
            busy = busy || !b.deferredReply.empty();
        if (busy)
            return;
        const auto nl = rx_.find('\n');
        if (nl == std::string::npos)
            return;
        std::string line = rx_.substr(0, nl);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!processLine(line))
            return;
        rx_.erase(0, nl + 1);
    }
}

bool Emulator::processLine(const std::string &raw)
{
    const std::string clean = cleanLine(raw);
    if (clean.size() > static_cast<size_t>(kMaxLineLength)) {
        out("error:11");
        return true;
    }
    if (clean.empty()) {
        out("ok");
        return true;
    }
    const std::string u = upper(clean);
    if (u[0] == '$' && u.rfind("$J=", 0) != 0) {
        const MachineState st = state();
        if (st != MachineState::Idle && st != MachineState::Alarm && st != MachineState::Check) {
            out("error:8");
            return true;
        }
        systemCommand(u);
        return true;
    }
    const bool jog = u.rfind("$J=", 0) == 0;
    if (jog) {
        if (alarm_) {
            out("error:8");
            return true;
        }
        const MachineState st = state();
        if (st != MachineState::Idle && st != MachineState::Jog) {
            out("error:8");
            return true;
        }
    } else if (alarm_) {
        out("error:9");
        return true;
    }
    if (syncCommand(u) && !blocks_.empty())
        return false;   // espera a que terminen los movimientos
    if (static_cast<int>(blocks_.size()) >= kPlannerBlocks)
        return false;   // planificador lleno: el «ok» llegará cuando haya sitio
    execute(clean, u);
    return true;
}

void Emulator::systemCommand(const std::string &u)
{
    if (u == "$$") {
        for (const auto &[id, v] : settings_) {
            // Como GRBL 1.1: enteros los de tipo entero o máscara, con 3 decimales el resto
            const bool integer = id <= 10 || id == 13 || (id >= 20 && id <= 23) || id == 26 || id == 32;
            out("$" + std::to_string(id) + "=" + (integer ? std::to_string(static_cast<long>(std::lround(v))) : f3(v)));
        }
        out("ok");
        return;
    }
    if (u == "$#") {
        out("[G54:" + f3(cnc_.wcoX()) + "," + f3(cnc_.wcoY()) + "," + f3(cnc_.wcoZ()) + "]");
        for (const char *g : {"G55", "G56", "G57", "G58", "G59", "G28", "G30"})
            out(std::string("[") + g + ":0.000,0.000,0.000]");
        out("[G92:0.000,0.000,0.000]");
        out("[TLO:0.000]");
        out("[PRB:0.000,0.000,0.000:0]");
        out("ok");
        return;
    }
    if (u == "$G") {
        out("[GC:G" + std::to_string(motion_) + " G54 G17 G21 G90 G94 " + (spindleOn_ ? "M3" : "M5") + " M9 T0 F"
            + std::to_string(static_cast<long>(feed_)) + " S" + std::to_string(static_cast<long>(spindleS_)) + "]");
        out("ok");
        return;
    }
    if (u == "$I") {
        out("[VER:1.1h.20190825:]");
        out("[OPT:V,15,128]");
        out("ok");
        return;
    }
    if (u == "$N") {
        out("$N0=");
        out("$N1=");
        out("ok");
        return;
    }
    if (u == "$X") {
        if (alarm_)
            out("[MSG:Caution: Unlocked]");
        alarm_ = false;
        cnc_.clearAlarm();
        out("ok");
        return;
    }
    if (u == "$C") {
        checkMode_ = !checkMode_;
        out(checkMode_ ? "[MSG:Enabled]" : "[MSG:Disabled]");
        out("ok");
        return;
    }
    if (u == "$H") {
        if (settings_[22] < 0.5) {
            out("error:5");
            return;
        }
        Block b;
        b.start[0] = cnc_.mx(), b.start[1] = cnc_.my(), b.start[2] = cnc_.mz();
        const double pull = settings_[27];
        b.end[0] = -pull, b.end[1] = -pull, b.end[2] = -pull;
        b.duration = 4.0;
        b.homing = true;
        b.deferredReply = "ok";
        cnc_.setMachinePosition(b.end[0], b.end[1], b.end[2]);
        cnc_.clearAlarm();
        blocks_.push_back(b);
        return;
    }
    // $N=valor
    const auto eq = u.find('=');
    if (eq != std::string::npos && eq > 1) {
        const std::string key = u.substr(1, eq - 1);
        if (std::all_of(key.begin(), key.end(), [](unsigned char c) { return std::isdigit(c); })) {
            const int id = std::atoi(key.c_str());
            double v = 0;
            char *end = nullptr;
            const std::string val = u.substr(eq + 1);
            v = std::strtod(val.c_str(), &end);
            if (val.empty() || !end || *end != '\0') {
                out("error:2");
                return;
            }
            if (!settingInfo(id).name[0] && settings_.find(id) == settings_.end()) {
                out("error:3");
                return;
            }
            if (v < 0) {
                out("error:4");
                return;
            }
            settings_[id] = v;
            out("ok");
            return;
        }
    }
    out("error:3");
}

double Emulator::rateFor(const double a[3], const double b[3], bool rapid, double feed) const
{
    const double d[3] = {b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const double dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (dist < 1e-9)
        return 0;
    // Velocidad limitada por el eje más lento en proporción a su recorrido
    double limit = 1e12;
    const double maxRate[3] = {settings_.at(110), settings_.at(111), settings_.at(112)};
    for (int k = 0; k < 3; ++k)
        if (std::fabs(d[k]) > 1e-9)
            limit = std::min(limit, maxRate[k] * dist / std::fabs(d[k]));
    const double rate = rapid ? limit : std::min(limit, feed > 0 ? feed : limit);
    return dist / rate * 60.0;   // segundos
}

bool Emulator::outsideSoftLimits(const double p[3]) const
{
    if (settings_.at(20) < 0.5)
        return false;
    const double travel[3] = {settings_.at(130), settings_.at(131), settings_.at(132)};
    for (int k = 0; k < 3; ++k)
        if (p[k] > 1e-6 || p[k] < -travel[k] - 1e-6)
            return true;
    return false;
}

void Emulator::execute(const std::string &clean, const std::string &u)
{
    const bool jog = u.rfind("$J=", 0) == 0;
    if (checkMode_ && !jog) {
        out("ok");
        return;
    }
    double v = 0;
    const bool hasF = word(u, 'F', v);
    const double lineFeed = hasF ? v : feed_;
    if (hasF && !jog)
        feed_ = v;
    if (word(u, 'S', v))
        spindleS_ = v;
    if (hasCode(u, 'G', 0))
        motion_ = 0;
    if (hasCode(u, 'G', 1))
        motion_ = 1;
    if (hasCode(u, 'M', 3) || hasCode(u, 'M', 4))
        spindleOn_ = true;
    if (hasCode(u, 'M', 5) || hasCode(u, 'M', 2) || hasCode(u, 'M', 30))
        spindleOn_ = false;
    // G1 sin avance definido: error:22 (GRBL no inventa la velocidad)
    const bool axisWords = u.find('X') != std::string::npos || u.find('Y') != std::string::npos || u.find('Z') != std::string::npos;
    if (!jog && axisWords && motion_ == 1 && lineFeed <= 0 && !hasCode(u, 'G', 0) && !hasCode(u, 'G', 10)
        && !hasCode(u, 'G', 92) && !hasCode(u, 'G', 4)) {
        out("error:22");
        return;
    }
    const bool probe = hasCode(u, 'G', 38.2) || hasCode(u, 'G', 38.3) || hasCode(u, 'G', 38.4) || hasCode(u, 'G', 38.5);
    const bool dwell = hasCode(u, 'G', 4);

    const double p0[3] = {cnc_.mx(), cnc_.my(), cnc_.mz()};
    bool ok = true;
    const std::string reply = cnc_.execute(clean, ok);
    const double p1[3] = {cnc_.mx(), cnc_.my(), cnc_.mz()};
    std::string prb;
    for (const auto &l : lines(reply)) {
        const LineKind k = classify(l);
        if (k == LineKind::Alarm) {
            cnc_.setMachinePosition(p1[0], p1[1], p1[2]);
            // La sonda recorre su camino antes de la alarma; aquí se da al momento
            raiseAlarm(codeOf(l), true);
            return;
        }
        if (k == LineKind::Error || l.rfind("error:", 0) == 0) {
            int c = codeOf(l);
            if (c < 0) {
                out("[MSG:Emulador: choque con la placa simulada]");
                c = 33;
            }
            cnc_.setMachinePosition(p0[0], p0[1], p0[2]);
            out("error:" + std::to_string(c));
            return;
        }
        if (k == LineKind::Probe)
            prb = l;
    }
    if (outsideSoftLimits(p1)) {
        cnc_.setMachinePosition(p0[0], p0[1], p0[2]);
        if (jog) {
            out("error:15");
        } else {
            raiseAlarm(2, true);
        }
        return;
    }
    if (!jog)
        ++executed_;
    const bool moved = std::fabs(p1[0] - p0[0]) + std::fabs(p1[1] - p0[1]) + std::fabs(p1[2] - p0[2]) > 1e-9;
    if (!moved && !probe && !dwell) {
        out("ok");
        return;
    }
    Block b;
    std::copy(p0, p0 + 3, b.start);
    std::copy(p1, p1 + 3, b.end);
    b.jog = jog;
    if (dwell) {
        double secs = 0;
        word(u, 'P', secs);
        b.duration = std::max(0.0, secs);
        b.deferredReply = "ok";
    } else if (probe) {
        b.duration = rateFor(p0, p1, false, lineFeed);
        b.feedMove = true;
        b.deferredReply = (prb.empty() ? std::string() : prb + "\r\n") + "ok";
    } else {
        const bool rapid = !jog && motion_ == 0 && !hasCode(u, 'G', 1);
        b.rapid = rapid;
        b.feedMove = !rapid && !jog;
        b.duration = rateFor(p0, p1, rapid, lineFeed);
        out("ok");   // GRBL contesta al planificar, no al terminar
    }
    blocks_.push_back(b);
}

void Emulator::advance(double seconds)
{
    double dt = seconds * timeScale_;
    while (dt > 1e-12) {
        if (hold_) {
            holdDecel_ = std::max(0.0, holdDecel_ - dt);
            return;
        }
        if (blocks_.empty()) {
            pump();
            if (blocks_.empty())
                return;
            continue;
        }
        Block &b = blocks_.front();
        const double factor = b.feedMove ? ovFeed_ / 100.0 : b.rapid ? ovRapid_ / 100.0 : 1.0;
        const double remaining = (b.duration - b.elapsed) / factor;
        if (dt < remaining) {
            b.elapsed += dt * factor;
            return;
        }
        dt -= std::max(0.0, remaining);
        const Block done = b;
        blocks_.pop_front();
        if (done.homing) {
            homed_ = true;
            alarm_ = false;
        }
        if (!done.deferredReply.empty())
            for (const auto &l : lines(done.deferredReply))
                out(l);
        pump();
    }
}

std::string Emulator::statusReport()
{
    ++reports_;
    const MachineState st = state();
    std::string s = "<" + stateKeyword(st);
    if (st == MachineState::Hold)
        s += holdDecel_ > 0 ? ":1" : ":0";
    double p[3];
    currentPosition(p);
    const double wco[3] = {cnc_.wcoX(), cnc_.wcoY(), cnc_.wcoZ()};
    const int mask = static_cast<int>(std::lround(settings_[10]));
    if (mask & 1)
        s += "|MPos:" + f3(p[0]) + "," + f3(p[1]) + "," + f3(p[2]);
    else
        s += "|WPos:" + f3(p[0] - wco[0]) + "," + f3(p[1] - wco[1]) + "," + f3(p[2] - wco[2]);
    if (mask & 2)
        s += "|Bf:" + std::to_string(kPlannerBlocks - static_cast<int>(blocks_.size())) + ","
             + std::to_string(kRxBufferSize - static_cast<int>(rx_.size()));
    double feed = 0;
    if (!blocks_.empty() && !hold_) {
        const Block &b = blocks_.front();
        const double d = std::sqrt(std::pow(b.end[0] - b.start[0], 2) + std::pow(b.end[1] - b.start[1], 2)
                                   + std::pow(b.end[2] - b.start[2], 2));
        const double factor = b.feedMove ? ovFeed_ / 100.0 : b.rapid ? ovRapid_ / 100.0 : 1.0;
        feed = b.duration > 0 ? d / b.duration * 60.0 * factor : 0;
    }
    s += "|FS:" + std::to_string(static_cast<long>(std::lround(feed))) + ","
         + std::to_string(static_cast<long>(std::lround(spindleOn_ ? spindleS_ * ovSpindle_ / 100.0 : 0.0)));
    const bool wcoChanged = wco[0] != lastWco_[0] || wco[1] != lastWco_[1] || wco[2] != lastWco_[2];
    const bool ovChanged = ovFeed_ != lastOv_[0] || ovRapid_ != lastOv_[1] || ovSpindle_ != lastOv_[2];
    // Como GRBL: WCO y Ov solo de vez en cuando (o al cambiar), nunca juntos
    if (wcoChanged || reports_ % 10 == 0) {
        s += "|WCO:" + f3(wco[0]) + "," + f3(wco[1]) + "," + f3(wco[2]);
        std::copy(wco, wco + 3, lastWco_);
    } else if (ovChanged || reports_ % 10 == 5) {
        s += "|Ov:" + std::to_string(ovFeed_) + "," + std::to_string(ovRapid_) + "," + std::to_string(ovSpindle_);
        lastOv_[0] = ovFeed_, lastOv_[1] = ovRapid_, lastOv_[2] = ovSpindle_;
        if (spindleOn_)
            s += "|A:S";
    }
    return s + ">";
}

} // namespace adza::grbl
