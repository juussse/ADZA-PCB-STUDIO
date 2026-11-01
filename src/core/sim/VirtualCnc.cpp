// SPDX-License-Identifier: MIT
#include "VirtualCnc.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>

namespace adza::sim {

namespace {
constexpr double kPi = 3.14159265358979323846;

std::string fmt3(double v)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.3f", v);
    return b;
}
} // namespace

struct VirtualCnc::Words {
    std::vector<double> g;
    bool hasX = false, hasY = false, hasZ = false, hasF = false, hasL = false, hasP = false;
    double x = 0, y = 0, z = 0, f = 0, l = 0, p = 0;
    bool hasM = false;
    std::vector<double> m;
    bool hasG(double v) const
    {
        return std::any_of(g.begin(), g.end(), [v](double a) { return std::fabs(a - v) < 1e-6; });
    }
};

VirtualCnc::VirtualCnc(const VirtualWorld &w) : world_(w) {}

void VirtualCnc::setTool(VirtualProbe p, double ballRadius, double extraLength)
{
    probe_ = p;
    radius_ = p == VirtualProbe::Ball3D ? std::max(0.0, ballRadius) : 0.0;
    // La máquina no se mueve: con una herramienta más larga la punta queda más abajo.
    // Si eso la mete en el material, el cabezal se sube (como al montarla a mano).
    extra_ = extraLength;
    const double need = contactMachineZ() + 1.0;
    if (mz_ < need)
        mz_ = need;
}

void VirtualCnc::boardToMachine(double u, double v, double &x, double &y) const
{
    const double a = world_.angleDeg * kPi / 180, c = std::cos(a), s = std::sin(a);
    x = world_.cornerX + c * u - s * v;
    y = world_.cornerY + s * u + c * v;
}

void VirtualCnc::machineToBoard(double x, double y, double &u, double &v) const
{
    const double a = world_.angleDeg * kPi / 180, c = std::cos(a), s = std::sin(a);
    const double dx = x - world_.cornerX, dy = y - world_.cornerY;
    u = c * dx + s * dy;
    v = -s * dx + c * dy;
}

double VirtualCnc::copperZ(double x, double y) const
{
    const double dx = x - world_.cornerX, dy = y - world_.cornerY;
    double z = world_.surfaceZ + world_.tiltX * dx + world_.tiltY * dy;
    if (world_.waveAmplitude != 0 && world_.wavePeriod > 0)
        z += world_.waveAmplitude * std::sin(2 * kPi * dx / world_.wavePeriod) * std::cos(2 * kPi * dy / world_.wavePeriod);
    return z;
}

bool VirtualCnc::boardAt(double x, double y) const
{
    double u, v;
    machineToBoard(x, y, u, v);
    if (u < 0 || v < 0 || u > world_.width || v > world_.height)
        return false;
    for (const auto &h : world_.holes)
        if (std::hypot(u - h.u, v - h.v) < h.diameter / 2)
            return false;
    return true;
}

double VirtualCnc::clearance(double x, double y, double z, bool forProbe) const
{
    const double r = radius_;
    const bool ball = probe_ == VirtualProbe::Ball3D;
    const double cx = x + (ball ? pox_ : 0.0), cy = y + (ball ? poy_ : 0.0), cz = z - extra_ + r;   // centro de la bola (o la punta si r = 0)
    const double copper = copperZ(cx, cy);
    const double spoil = copper - world_.thickness;    // base de sacrificio bajo la placa
    const bool continuity = probe_ != VirtualProbe::Ball3D;
    const double top = copper + (forProbe && continuity ? plate_ : 0.0);

    // Distancia en planta a la zona sólida de la placa (rectángulo menos agujeros)
    double u, v;
    machineToBoard(cx, cy, u, v);
    double d2 = 0;
    const double ox = std::max({0.0, -u, u - world_.width}), oy = std::max({0.0, -v, v - world_.height});
    if (ox > 0 || oy > 0) {
        d2 = std::hypot(ox, oy);
    } else {
        for (const auto &h : world_.holes) {
            const double rho = std::hypot(u - h.u, v - h.v);
            if (rho < h.diameter / 2) {
                d2 = h.diameter / 2 - rho;
                break;
            }
        }
    }
    double board;
    if (d2 > 0 || cz > top || cz < spoil) {
        const double dz = cz > top ? cz - top : (cz < spoil ? spoil - cz : 0.0);
        board = std::hypot(d2, dz);
    } else {
        board = -std::min(top - cz, cz - spoil);   // dentro del material
    }
    const double base = cz - spoil;                 // base de sacrificio (por todas partes)
    return std::min(board, base) - r;
}

bool VirtualCnc::travel(double x, double y, double z, bool forProbe)
{
    if (!forProbe && spindle_ && probe_ == VirtualProbe::Tool) {
        mx_ = x, my_ = y, mz_ = z;   // cortando
        return false;
    }
    const double sx = mx_, sy = my_, sz = mz_;
    const double L = std::sqrt((x - sx) * (x - sx) + (y - sy) * (y - sy) + (z - sz) * (z - sz));
    if (L < 1e-12)
        return false;
    auto at = [&](double t) { return clearance(sx + (x - sx) * t, sy + (y - sy) * t, sz + (z - sz) * t, forProbe); };
    // Si ya empieza rozando (la herramienta quedó una micra dentro por el redondeo del mapa de
    // alturas), un movimiento que se aleja no es un choque: solo lo es dejar la holgura aún menor.
    const double c0 = at(0.0);
    const double kTouch = c0 < -1e-6 ? c0 - 1e-9 : -1e-6;
    // Avance por esferas: la holgura limita cuánto se puede avanzar sin tocar
    double t = 0, prev = 0;
    bool hit = false;
    for (int guard = 0; guard < 2000000; ++guard) {
        const double c = at(t);
        if (c < kTouch) {
            hit = true;
            break;
        }
        if (t >= 1.0)
            break;
        prev = t;
        t = std::min(1.0, t + std::max(0.002, 0.9 * c) / L);
    }
    if (hit) {
        double a = prev, b = t;
        for (int i = 0; i < 50; ++i) {
            const double m = (a + b) / 2;
            (at(m) < kTouch ? b : a) = m;
        }
        t = a;
    } else {
        t = 1.0;
    }
    mx_ = sx + (x - sx) * t;
    my_ = sy + (y - sy) * t;
    mz_ = sz + (z - sz) * t;
    return hit;
}

bool VirtualCnc::touchingCopper() const
{
    if (!world_.copperOnTop)
        return false;
    const double tip = mz_ - extra_;
    double u, v;
    machineToBoard(mx_, my_, u, v);
    if (!boardAt(mx_, my_))
        return false;
    return std::fabs(tip - (copperZ(mx_, my_) + plate_)) < 2e-3;
}

double VirtualCnc::tipGap() const
{
    const double tip = mz_ - extra_;
    if (boardAt(mx_, my_))
        return tip - copperZ(mx_, my_);
    return tip - (copperZ(mx_, my_) - world_.thickness);
}

double VirtualCnc::contactMachineZ() const
{
    const double below = boardAt(mx_, my_) ? copperZ(mx_, my_) : copperZ(mx_, my_) - world_.thickness;
    return below + extra_;
}

void VirtualCnc::beginMotion()
{
    motion_last_ = Motion{};
    motion_last_.from[0] = mx_, motion_last_.from[1] = my_, motion_last_.from[2] = mz_;
}

void VirtualCnc::endMotion(double feed, bool rapid, bool probe)
{
    motion_last_.to[0] = mx_, motion_last_.to[1] = my_, motion_last_.to[2] = mz_;
    motion_last_.feed = feed;
    motion_last_.rapid = rapid;
    motion_last_.probe = probe;
    const double d = std::hypot(mx_ - motion_last_.from[0], my_ - motion_last_.from[1], mz_ - motion_last_.from[2]);
    motion_last_.moved = d > 1e-9;
}

std::string VirtualCnc::execute(const std::string &raw, bool &ok)
{
    ok = true;
    motion_last_ = Motion{};
    // Mayúsculas y sin comentarios
    std::string l;
    int paren = 0;
    for (char ch : raw) {
        if (ch == '(')
            ++paren;
        else if (ch == ')')
            paren = std::max(0, paren - 1);
        else if (!paren && ch != ';')
            l.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(ch))));
    }
    l.erase(0, l.find_first_not_of(" \t\r\n"));
    while (!l.empty() && std::isspace(static_cast<unsigned char>(l.back())))
        l.pop_back();
    if (l.empty())
        return "ok";
    if (l == "?") {
        return "<" + std::string(alarm_ ? "Alarm" : "Idle") + "|MPos:" + fmt3(mx_) + "," + fmt3(my_) + "," + fmt3(mz_)
               + "|WCO:" + fmt3(wx_) + "," + fmt3(wy_) + "," + fmt3(wz_) + ">";
    }
    if (l == "$#")
        return "[G54:" + fmt3(wx_) + "," + fmt3(wy_) + "," + fmt3(wz_) + "]\nok";
    if (l.rfind("$X", 0) == 0) {
        alarm_ = false;
        return "ok";
    }
    if (l == "$H") {
        // Búsqueda de origen: los finales de carrera están en el cero de la máquina
        // (esquina de X e Y mínimas, Z arriba); retirada de 1 mm como en GRBL ($27)
        mx_ = 1.0, my_ = 1.0, mz_ = -1.0;
        alarm_ = false;
        return "ok";
    }
    if (alarm_) {
        ok = false;
        return "error:9 (máquina en alarma: desbloquee con $X)";
    }
    const bool jog = l.rfind("$J=", 0) == 0;
    if (!jog && l[0] == '$')
        return "ok";
    if (jog)
        l = l.substr(3);

    Words w;
    for (size_t i = 0; i < l.size();) {
        const char c = l[i];
        if (!std::isalpha(static_cast<unsigned char>(c))) {
            ++i;
            continue;
        }
        size_t j = i + 1;
        while (j < l.size() && (std::isdigit(static_cast<unsigned char>(l[j])) || l[j] == '.' || l[j] == '-' || l[j] == '+'
                                || l[j] == ' ')) {
            if (l[j] == ' ' && j + 1 < l.size() && std::isalpha(static_cast<unsigned char>(l[j + 1])))
                break;
            ++j;
        }
        std::string num;
        for (size_t k = i + 1; k < j; ++k)
            if (l[k] != ' ')
                num.push_back(l[k]);
        double v = 0;
        try {
            v = num.empty() ? 0 : std::stod(num);
        } catch (...) {
            ok = false;
            return "error:2 (número incorrecto)";
        }
        switch (c) {
        case 'G': w.g.push_back(v); break;
        case 'X': w.hasX = true, w.x = v; break;
        case 'Y': w.hasY = true, w.y = v; break;
        case 'Z': w.hasZ = true, w.z = v; break;
        case 'F': w.hasF = true, w.f = v; break;
        case 'L': w.hasL = true, w.l = v; break;
        case 'P': w.hasP = true, w.p = v; break;
        case 'M': w.hasM = true, w.m.push_back(v); break;
        default: break;
        }
        i = j;
    }
    const bool hasAxis = w.hasX || w.hasY || w.hasZ;
    auto target = [&](bool rel, double &tx, double &ty, double &tz) {
        tx = w.hasX ? (rel ? mx_ + w.x : w.x + wx_) : mx_;
        ty = w.hasY ? (rel ? my_ + w.y : w.y + wy_) : my_;
        tz = w.hasZ ? (rel ? mz_ + w.z : w.z + wz_) : mz_;
    };

    if (jog) {
        if (!hasAxis || !w.hasF) {
            ok = false;
            return "error:22 (jog sin ejes o sin avance)";
        }
        double tx, ty, tz;
        target(w.hasG(91), tx, ty, tz);
        beginMotion();
        const bool crash = travel(tx, ty, tz, false);
        endMotion(w.f, false, false);
        if (crash) {
            ok = false;
            return "error:choque (simulación: la herramienta tocaría la placa; movimiento detenido)";
        }
        return "ok";
    }
    if (w.hasF)
        feed_ = w.f;

    if (w.hasG(91))
        relative_ = true;
    if (w.hasG(90))
        relative_ = false;
    if (w.hasG(10)) {
        if (!(w.hasL && std::lround(w.l) == 20)) {
            ok = false;
            return "error:20 (solo se admite G10 L20)";
        }
        if (w.hasX)
            wx_ = mx_ - w.x;
        if (w.hasY)
            wy_ = my_ - w.y;
        if (w.hasZ)
            wz_ = mz_ - w.z;
        return "ok";
    }
    const bool g382 = w.hasG(38.2), g383 = w.hasG(38.3);
    if (g382 || g383) {
        if (!hasAxis || !w.hasF) {
            ok = false;
            return "error:22 (G38 sin ejes o sin avance)";
        }
        const bool ball = probe_ == VirtualProbe::Ball3D;
        if (clearance(mx_, my_, mz_, true) < 1e-4 && (ball || touchingCopper())) {
            alarm_ = true;
            ok = false;
            return "ALARM:4 (la sonda ya estaba en contacto al empezar)";
        }
        double tx, ty, tz;
        target(relative_, tx, ty, tz);
        beginMotion();
        const bool hit = travel(tx, ty, tz, true);
        endMotion(w.f, false, true);
        const bool trig = hit && (ball || touchingCopper());
        const std::string prb = "[PRB:" + fmt3(mx_) + "," + fmt3(my_) + "," + fmt3(mz_) + ":" + (trig ? "1" : "0") + "]";
        if (trig)
            return prb + "\nok";
        if (hit) {
            // Continuidad: tocó algo que no conduce (FR-4, base): choque sin disparo
            if (g382) {
                alarm_ = true;
                ok = false;
                return "ALARM:5 (choque sin contacto eléctrico: la sonda de continuidad solo detecta el cobre)";
            }
            return prb + "\nok";
        }
        if (g382) {
            alarm_ = true;
            ok = false;
            return "ALARM:5 (la sonda no tocó nada en el recorrido)";
        }
        return prb + "\nok";
    }
    for (double mv : w.m) {
        const long mc = std::lround(mv);
        if (mc == 3 || mc == 4)
            spindle_ = true;
        if (mc == 5 || mc == 2 || mc == 30)
            spindle_ = false;
    }
    if (w.hasG(0))
        motion_ = 0;
    if (w.hasG(1))
        motion_ = 1;
    if (hasAxis && !w.hasG(4) && !w.hasG(53) && !w.hasG(28)) {
        double tx, ty, tz;
        target(relative_, tx, ty, tz);
        beginMotion();
        const bool crash = travel(tx, ty, tz, false);
        endMotion(motion_ == 0 ? 0.0 : feed_, motion_ == 0, false);
        if (crash) {
            ok = false;
            return "error:choque (simulación: la herramienta tocaría la placa; movimiento detenido)";
        }
    }
    return "ok";
}

} // namespace adza::sim
