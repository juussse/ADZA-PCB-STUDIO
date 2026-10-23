// SPDX-License-Identifier: MIT
#include "GcodeProgram.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <limits>
#include <map>
#include <set>

namespace adza::gcode {

namespace {

constexpr double kInf = std::numeric_limits<double>::infinity();
constexpr double kPi = 3.14159265358979323846;

std::string trim(const std::string &s)
{
    size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a])))
        ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1])))
        --b;
    return s.substr(a, b - a);
}

struct Word {
    char letter;
    double value;
};

/// Clave estable de un código G con decimal (38.2 → 382).
int gKey(double v) { return static_cast<int>(std::lround(v * 10)); }

double &axisRef(cam::Point3 &p, int a) { return a == 0 ? p.x : a == 1 ? p.y : p.z; }
double axisOf(const cam::Point3 &p, int a) { return a == 0 ? p.x : a == 1 ? p.y : p.z; }

} // namespace

ArcCheck arcPoints(const cam::Point3 &from, const cam::Point3 &to, int plane, bool cw, bool useR, double R, double offA,
                   double offB, double tol, std::vector<cam::Point3> &out, double *radiusError)
{
    out.clear();
    // Ejes del plano como en GRBL: (eje 0, eje 1, lineal)
    int a0 = 0, a1 = 1, al = 2;
    if (plane == 18)
        a0 = 2, a1 = 0, al = 1;
    else if (plane == 19)
        a0 = 1, a1 = 2, al = 0;
    const double su = axisOf(from, a0), sv = axisOf(from, a1);
    const double tu = axisOf(to, a0), tv = axisOf(to, a1);
    double cu, cv;
    if (useR) {
        const double x = tu - su, y = tv - sv;
        double r = R;
        double h = 4.0 * r * r - x * x - y * y;
        if (h < 0 || (x == 0 && y == 0)) {
            out.push_back(to);
            return ArcCheck::ImpossibleRadius;
        }
        h = -std::sqrt(h) / std::hypot(x, y);
        if (!cw)
            h = -h;
        if (r < 0)
            h = -h;
        cu = su + 0.5 * (x - y * h);
        cv = sv + 0.5 * (y + x * h);
    } else {
        cu = su + offA;
        cv = sv + offB;
    }
    const double r0 = std::hypot(su - cu, sv - cv);
    const double r1 = std::hypot(tu - cu, tv - cv);
    ArcCheck res = ArcCheck::Ok;
    if (std::fabs(r1 - r0) > 0.005 && std::fabs(r1 - r0) > 0.001 * r0)
        res = ArcCheck::RadiusMismatch;
    if (radiusError)
        *radiusError = std::fabs(r1 - r0);
    const double ang0 = std::atan2(sv - cv, su - cu);
    const double ang1 = std::atan2(tv - cv, tu - cu);
    double sweep = ang1 - ang0;
    const bool full = std::fabs(tu - su) < 1e-9 && std::fabs(tv - sv) < 1e-9;
    if (cw) {
        if (sweep >= -1e-12)
            sweep -= 2 * kPi;
        if (full)
            sweep = -2 * kPi;
    } else {
        if (sweep <= 1e-12)
            sweep += 2 * kPi;
        if (full)
            sweep = 2 * kPi;
    }
    const double t = std::max(1e-4, tol);
    const double seg = r0 > t ? 2 * std::sqrt(t * (2 * r0 - t)) : r0;
    const int n = std::clamp(static_cast<int>(std::ceil(std::fabs(sweep) * r0 / std::max(seg, 1e-6))), 1, 100000);
    const double l0 = axisOf(from, al), l1 = axisOf(to, al);
    out.reserve(static_cast<size_t>(n));
    for (int k = 1; k <= n; ++k) {
        if (k == n) {
            out.push_back(to);
            break;
        }
        const double f = static_cast<double>(k) / n;
        const double a = ang0 + sweep * f;
        cam::Point3 p;
        axisRef(p, a0) = cu + r0 * std::cos(a);
        axisRef(p, a1) = cv + r0 * std::sin(a);
        axisRef(p, al) = l0 + (l1 - l0) * f;
        out.push_back(p);
    }
    return res;
}

namespace {

struct Parser {
    const MotionLimits &lim;
    Program prog;

    // Estado modal
    int motion = 0;            // gKey: 0, 10, 20, 30, 800 (G80) o -1 (ninguno)
    bool absolute = true;
    double unit = 1.0;         // mm por unidad del programa
    int plane = 17;
    double feed = 0;           // mm/min
    double spindle = 0;
    int spindleDir = 0;
    cam::Point3 pos{0, 0, 0};  // en el sistema interno (trabajo, sin G92)
    cam::Point3 g92{0, 0, 0};  // desplazamiento G92
    bool ended = false;
    std::vector<std::string> recentComments;
    std::set<std::string> warnedOnce;

    explicit Parser(const MotionLimits &l) : lim(l) {}

    void diag(Severity s, int line, const std::string &m) { prog.diagnostics.push_back({s, line, m}); }
    void once(Severity s, int line, const std::string &key, const std::string &m)
    {
        if (warnedOnce.insert(key).second)
            diag(s, line, m);
    }

    void addEvent(EventKind k, int line, std::string text = {}, double seconds = 0)
    {
        Event e;
        e.kind = k;
        e.line = line;
        e.moveIndex = prog.moves.size();
        e.text = std::move(text);
        e.seconds = seconds;
        prog.events.push_back(std::move(e));
    }

    void addMove(const cam::Point3 &to, MoveKind kind, int line)
    {
        Move m;
        m.from = pos;
        m.to = to;
        m.kind = kind;
        m.feed = feed;
        m.spindle = spindle;
        m.spindleDir = spindleDir;
        m.line = line;
        prog.moves.push_back(m);
        pos = to;
        if (kind != MoveKind::Rapid)
            recentComments.clear();   // el texto de una pausa son los comentarios desde el último corte
    }

    void arc(const cam::Point3 &target, bool cw, bool hasI, bool hasJ, bool hasK, double I, double J, double K, bool hasR,
             double R, int line)
    {
        // Desplazamientos al centro en el orden de ejes del plano (G17: I J; G18: K I; G19: J K)
        const bool hasOff = plane == 18 ? (hasK || hasI) : plane == 19 ? (hasJ || hasK) : (hasI || hasJ);
        const double offA = plane == 18 ? K : plane == 19 ? J : I;
        const double offB = plane == 18 ? I : plane == 19 ? K : J;
        if (!hasR && !hasOff) {
            diag(Severity::Error, line, "Arco sin desplazamientos al centro ni R (GRBL: error:26)");
            return;
        }
        std::vector<cam::Point3> pts;
        double rerr = 0;
        const ArcCheck chk = arcPoints(pos, target, plane, cw, hasR, R, offA, offB, lim.arcTolerance, pts, &rerr);
        if (chk == ArcCheck::ImpossibleRadius)
            diag(Severity::Error, line, "Arco con radio R imposible para esos puntos (GRBL: error:33)");
        else if (chk == ArcCheck::RadiusMismatch)
            diag(Severity::Error, line,
                 "El punto final del arco no está a la misma distancia del centro (diferencia " + formatNumber(rerr, 4)
                     + " mm; GRBL: error:33)");
        for (const auto &p : pts)
            addMove(p, MoveKind::Feed, line);
    }

    void block(const std::string &raw, int line)
    {
        // --- Separar comentarios y palabras ------------------------------
        std::string code;
        size_t significant = 0;
        for (size_t i = 0; i < raw.size(); ++i) {
            const char c = raw[i];
            if (c == '(') {
                const size_t e = raw.find(')', i);
                const std::string txt = trim(raw.substr(i + 1, (e == std::string::npos ? raw.size() : e) - i - 1));
                if (txt.rfind("ADZA:", 0) == 0)
                    addEvent(EventKind::Marker, line, txt);
                else if (!txt.empty())
                    recentComments.push_back(txt);
                if (e == std::string::npos) {
                    diag(Severity::Error, line, "Comentario sin cerrar");
                    break;
                }
                i = e;
                continue;
            }
            if (c == ';') {
                const std::string txt = trim(raw.substr(i + 1));
                if (!txt.empty())
                    recentComments.push_back(txt);
                break;
            }
            if (std::isspace(static_cast<unsigned char>(c)))
                continue;
            code.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            ++significant;
        }
        if (code.empty() || code == "%")
            return;
        if (significant > 80)
            diag(Severity::Warning, line, "Línea de más de 80 caracteres: puede desbordar el búfer de línea de GRBL");
        if (code[0] == '$' || code[0] == '?' || code[0] == '~' || code[0] == '!') {
            diag(Severity::Warning, line, "Comando de sistema de GRBL dentro del programa: no se simula");
            return;
        }
        if (ended) {
            once(Severity::Warning, line, "after-end", "Hay órdenes después del fin de programa (M2/M30)");
            ended = false;
        }

        std::vector<Word> words;
        for (size_t i = 0; i < code.size();) {
            const char L = code[i];
            if (!std::isalpha(static_cast<unsigned char>(L))) {
                diag(Severity::Error, line, std::string("Se esperaba una letra y hay «") + L + "» (GRBL: error:1)");
                return;
            }
            size_t j = i + 1;
            while (j < code.size() && (std::isdigit(static_cast<unsigned char>(code[j])) || code[j] == '.' || code[j] == '-' || code[j] == '+'))
                ++j;
            const std::string num = code.substr(i + 1, j - i - 1);
            char *end = nullptr;
            const double v = std::strtod(num.c_str(), &end);
            if (num.empty() || end != num.c_str() + num.size() || !std::isfinite(v)) {
                diag(Severity::Error, line, std::string("Número no válido tras «") + L + "» (GRBL: error:2)");
                return;
            }
            words.push_back({L, v});
            i = j;
        }

        // --- Clasificar ----------------------------------------------------
        std::vector<int> gs, ms;
        std::map<char, double> val;
        for (const auto &w : words) {
            if (w.letter == 'G')
                gs.push_back(gKey(w.value));
            else if (w.letter == 'M')
                ms.push_back(static_cast<int>(std::lround(w.value)));
            else if (w.letter == 'N')
                continue;
            else {
                if (val.count(w.letter))
                    diag(Severity::Error, line, std::string("Palabra «") + w.letter + "» repetida (GRBL: error:25)");
                val[w.letter] = w.value;
            }
        }
        for (const auto &[L, v] : val) {
            (void)v;
            if (std::string("XYZIJKRFSPTL").find(L) == std::string::npos) {
                diag(Severity::Error, line, std::string("Palabra «") + L + "» no admitida por GRBL (error:20)");
                return;
            }
        }
        auto has = [&](char c) { return val.count(c) > 0; };

        int motionThisBlock = -1;   // G0/G1/G2/G3/G38.x/G80 de esta línea
        bool nonModal92 = false, dwell = false, skipMotion = false;
        for (int g : gs) {
            switch (g) {
            case 0: case 10: case 20: case 30: case 382: case 383: case 384: case 385: case 800:
                motionThisBlock = g;
                break;
            case 40: dwell = true; break;
            case 170: plane = 17; break;
            case 180: plane = 18; break;
            case 190: plane = 19; break;
            case 200: unit = 25.4; once(Severity::Info, line, "inch", "El programa está en pulgadas (G20)"); break;
            case 210: unit = 1.0; break;
            case 900: absolute = true; break;
            case 910: absolute = false; break;
            case 911: break;                      // centros de arco incrementales (por defecto)
            case 940: break;
            case 930:
                diag(Severity::Error, line, "G93 (avance en tiempo inverso) no se simula");
                break;
            case 540: case 550: case 560: case 570: case 580: case 590:
                if (g != 540)
                    once(Severity::Info, line, "wcs", "Usa otro sistema de coordenadas de trabajo (G55–G59)");
                break;
            case 920:
                nonModal92 = true;
                break;
            case 921:
                g92 = {0, 0, 0};
                break;
            case 530:
                diag(Severity::Warning, line, "G53 (coordenadas de máquina): el movimiento no se simula");
                skipMotion = true;
                break;
            case 280: case 300:
                diag(Severity::Warning, line, "G28/G30 (posición guardada de la máquina): el movimiento no se simula");
                skipMotion = true;
                break;
            case 281: case 301:
                break;
            case 100:
                diag(Severity::Warning, line, "G10 cambia el sistema de coordenadas: la simulación no lo aplica");
                skipMotion = true;
                break;
            case 400: case 490: case 610: case 431: case 432:
                break;                            // compensación / modo de trayectoria: sin efecto
            case 810: case 820: case 830: case 840: case 850: case 860: case 870: case 880: case 890: case 730:
                diag(Severity::Error, line, "Ciclo fijo de taladrado (G81–G89/G73): GRBL 1.1 no lo admite (error:20)");
                return;
            default: {
                char b[64];
                std::snprintf(b, sizeof b, "G%g no admitido por GRBL 1.1 (error:20)", g / 10.0);
                diag(Severity::Error, line, b);
                return;
            }
            }
        }
        // Avance y husillo (antes del movimiento, como en GRBL)
        if (has('F')) {
            if (val['F'] <= 0)
                diag(Severity::Error, line, "Avance F nulo o negativo");
            feed = val['F'] * unit;
        }
        if (has('T'))
            once(Severity::Info, line, "T", "Las palabras T se aceptan pero GRBL no cambia de herramienta solo");
        bool spindleChanged = false;
        if (has('S')) {
            if (val['S'] < 0)
                diag(Severity::Error, line, "Velocidad S negativa");
            if (val['S'] != spindle && spindleDir != 0)
                spindleChanged = true;
            spindle = val['S'];
        }
        bool pause = false, end = false;
        for (int m : ms) {
            switch (m) {
            case 3: case 4:
                if (spindleDir != m)
                    spindleChanged = true;
                spindleDir = m;
                break;
            case 5:
                if (spindleDir != 0)
                    spindleChanged = true;
                spindleDir = 0;
                break;
            case 0: pause = true; break;
            case 1:
                once(Severity::Info, line, "M1", "M1 (parada opcional): GRBL 1.1 la ignora");
                break;
            case 2: case 30: end = true; break;
            case 7: case 8: case 9: case 56: break;
            case 6:
                diag(Severity::Error, line, "M6: GRBL 1.1 no tiene cambio de herramienta (error:20). Use una pausa M0");
                return;
            default:
                diag(Severity::Error, line, "M" + std::to_string(m) + " no admitido por GRBL 1.1 (error:20)");
                return;
            }
        }
        if (spindleChanged)
            addEvent(EventKind::Spindle, line, spindleDir == 0 ? "Husillo apagado" : "Husillo/láser S" + formatNumber(spindle, 0));
        if (dwell) {
            const double p = has('P') ? val['P'] : 0;
            if (p < 0)
                diag(Severity::Error, line, "G4 con P negativo");
            addEvent(EventKind::Dwell, line, "Espera " + formatNumber(p, 2) + " s", std::max(0.0, p));
        }

        // Coordenadas destino
        const bool axes = has('X') || has('Y') || has('Z');
        auto target = [&]() {
            cam::Point3 t = pos;
            auto one = [&](char c, double cur, double off) {
                if (!has(c))
                    return cur;
                const double v = val[c] * unit;
                return absolute ? v + off : cur + v;
            };
            t.x = one('X', pos.x, g92.x);
            t.y = one('Y', pos.y, g92.y);
            t.z = one('Z', pos.z, g92.z);
            return t;
        };
        if (nonModal92) {
            if (has('X')) g92.x = pos.x - val['X'] * unit;
            if (has('Y')) g92.y = pos.y - val['Y'] * unit;
            if (has('Z')) g92.z = pos.z - val['Z'] * unit;
            diag(Severity::Warning, line, "G92 desplaza las coordenadas del programa: revise que sea intencionado");
        } else if (skipMotion || dwell) {
            // sin movimiento simulado
        } else if (motionThisBlock >= 0 || axes) {
            if (motionThisBlock >= 0 && (motionThisBlock < 382 || motionThisBlock == 800))
                motion = motionThisBlock;                 // G0/G1/G2/G3/G80 son modales
            const int m = motionThisBlock >= 382 && motionThisBlock <= 385 ? motionThisBlock : motion;
            if (axes && (m == 800 || m < 0)) {
                diag(Severity::Error, line, "Coordenadas sin modo de movimiento activo (GRBL: error:31)");
            } else if (axes) {
                const cam::Point3 t = target();
                if (m == 0) {
                    addMove(t, MoveKind::Rapid, line);
                } else {
                    if (feed <= 0)
                        diag(Severity::Error, line, "Movimiento de avance sin F definido (GRBL: error:22)");
                    if (m == 10)
                        addMove(t, MoveKind::Feed, line);
                    else if (m == 20 || m == 30)
                        arc(t, m == 20, has('I'), has('J'), has('K'), has('I') ? val['I'] * unit : 0,
                            has('J') ? val['J'] * unit : 0, has('K') ? val['K'] * unit : 0, has('R'),
                            has('R') ? val['R'] * unit : 0, line);
                    else {
                        once(Severity::Info, line, "probe", "Hay mediciones con sonda (G38.x): se simula el recorrido completo");
                        addMove(t, MoveKind::Probe, line);
                    }
                }
            } else if (motionThisBlock == 20 || motionThisBlock == 30) {
                diag(Severity::Error, line, "Arco sin coordenadas (GRBL: error:26)");
            }
        }
        if (pause) {
            std::string txt;
            for (const auto &c : recentComments) {
                if (c.find_first_not_of("-=* ") == std::string::npos)
                    continue;
                if (!txt.empty())
                    txt += " ";
                txt += c;
            }
            recentComments.clear();
            addEvent(EventKind::Pause, line, txt.empty() ? std::string("Pausa (M0)") : txt);
            ++prog.pauseCount;
        }
        if (end) {
            addEvent(EventKind::End, line, "Fin del programa");
            ended = true;
        }
    }
};

// ---------------------------------------------------------------------------
// Planificador
// ---------------------------------------------------------------------------
void plan(Program &p, const MotionLimits &lim)
{
    const size_t n = p.moves.size();
    // Paradas: índices de movimiento antes de los cuales la velocidad es 0
    std::vector<char> stopBefore(n + 1, 0);
    stopBefore[0] = 1;
    stopBefore[n] = 1;
    for (const auto &e : p.events)
        if (e.kind != EventKind::Marker && e.moveIndex <= n)
            stopBefore[e.moveIndex] = 1;

    struct Blk {
        double L = 0, ux = 0, uy = 0, uz = 0, vn = 0, a = 0, vj = 0, ve = 0;
    };
    std::vector<Blk> b(n);
    const double rx = std::max(1e-6, lim.maxRateXY / 60.0), rz = std::max(1e-6, lim.maxRateZ / 60.0);
    const double axy = std::max(1e-6, lim.accelXY), az = std::max(1e-6, lim.accelZ);
    for (size_t i = 0; i < n; ++i) {
        const auto &m = p.moves[i];
        const double dx = m.to.x - m.from.x, dy = m.to.y - m.from.y, dz = m.to.z - m.from.z;
        Blk &k = b[i];
        k.L = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (k.L < 1e-9)
            continue;
        k.ux = dx / k.L;
        k.uy = dy / k.L;
        k.uz = dz / k.L;
        double vn = m.kind == MoveKind::Rapid ? kInf : std::max(1e-6, m.feed / 60.0);
        double a = kInf;
        auto lim1 = [&](double u, double r, double acc) {
            if (std::fabs(u) > 1e-12) {
                vn = std::min(vn, r / std::fabs(u));
                a = std::min(a, acc / std::fabs(u));
            }
        };
        lim1(k.ux, rx, axy);
        lim1(k.uy, rx, axy);
        lim1(k.uz, rz, az);
        k.vn = vn;
        k.a = a;
    }
    // Velocidad máxima en cada unión (entrada del bloque i)
    long prev = -1;
    for (size_t i = 0; i < n; ++i) {
        if (stopBefore[i])
            prev = -1;
        Blk &k = b[i];
        if (k.L < 1e-9)
            continue;
        if (prev < 0) {
            k.vj = 0;
        } else {
            const Blk &q = b[static_cast<size_t>(prev)];
            const double cosT = -(q.ux * k.ux + q.uy * k.uy + q.uz * k.uz);
            double vj;
            if (cosT > 0.999999)
                vj = 0;
            else if (cosT < -0.999999)
                vj = kInf;
            else {
                const double s = std::sqrt(0.5 * (1 - cosT));
                vj = std::sqrt(std::min(q.a, k.a) * lim.junctionDeviation * s / (1 - s));
            }
            k.vj = std::min({vj, q.vn, k.vn});
        }
        prev = static_cast<long>(i);
    }
    // Búfer de anticipación: la máquina debe poder parar dentro de lo que tiene
    // planificado (los N bloques siguientes del mismo tramo).
    {
        const size_t N = static_cast<size_t>(std::max(1, lim.plannerBlocks));
        std::deque<double> dq;
        double sum = 0;
        for (size_t i = n; i-- > 0;) {
            if (stopBefore[i + 1]) {
                dq.clear();
                sum = 0;
            }
            dq.push_front(b[i].L);
            sum += b[i].L;
            if (dq.size() > N) {
                sum -= dq.back();
                dq.pop_back();
            }
            if (b[i].L > 1e-9)
                b[i].vj = std::min(b[i].vj, std::sqrt(2 * b[i].a * sum));
        }
    }
    // Pasada hacia atrás: la salida del último bloque de cada tramo es 0
    double exitV = 0;
    for (size_t i = n; i-- > 0;) {
        if (stopBefore[i + 1])
            exitV = 0;
        Blk &k = b[i];
        if (k.L < 1e-9)
            continue;
        k.ve = std::min(k.vj, std::sqrt(exitV * exitV + 2 * k.a * k.L));
        exitV = k.ve;
    }
    // Pasada hacia delante
    double entryV = 0;
    for (size_t i = 0; i < n; ++i) {
        if (stopBefore[i])
            entryV = 0;
        Blk &k = b[i];
        if (k.L < 1e-9)
            continue;
        k.ve = std::min(k.ve, entryV);
        entryV = std::sqrt(k.ve * k.ve + 2 * k.a * k.L);
    }
    // Tiempos
    double t = 0;
    size_t ev = 0;
    std::vector<size_t> order(p.events.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t x, size_t y) { return p.events[x].moveIndex < p.events[y].moveIndex; });
    for (size_t i = 0; i <= n; ++i) {
        while (ev < order.size() && p.events[order[ev]].moveIndex == i) {
            auto &e = p.events[order[ev]];
            e.time = t;
            if (e.kind == EventKind::Dwell) {
                t += e.seconds;
                p.dwellSeconds += e.seconds;
            }
            ++ev;
        }
        if (i == n)
            break;
        Blk &k = b[i];
        Move &m = p.moves[i];
        m.t0 = t;
        if (k.L >= 1e-9) {
            // Velocidad de salida = entrada del siguiente bloque del mismo tramo
            double vx = 0;
            for (size_t j = i + 1; j < n && !stopBefore[j]; ++j)
                if (b[j].L >= 1e-9) {
                    vx = b[j].ve;
                    break;
                }
            const double a = k.a, ve = k.ve, vn = std::max(k.vn, std::max(ve, vx));
            const double da = (vn * vn - ve * ve) / (2 * a), dd = (vn * vn - vx * vx) / (2 * a);
            double dt;
            if (da + dd <= k.L)
                dt = (vn - ve) / a + (vn - vx) / a + (k.L - da - dd) / vn;
            else {
                const double vp = std::sqrt(std::max(0.0, (2 * a * k.L + ve * ve + vx * vx) / 2));
                dt = std::max(0.0, (vp - ve) / a) + std::max(0.0, (vp - vx) / a);
            }
            t += dt;
            p.motionSeconds += dt;
        }
        m.t1 = t;
    }
    p.totalSeconds = t;
}

} // namespace

// ---------------------------------------------------------------------------
Program parseProgram(const std::string &text, const MotionLimits &limits)
{
    Parser ps(limits);
    int line = 0;
    size_t start = 0;
    while (start <= text.size()) {
        size_t e = text.find('\n', start);
        if (e == std::string::npos)
            e = text.size();
        std::string l = text.substr(start, e - start);
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        ++line;
        if (start < text.size() || !l.empty())
            ps.block(l, line);
        if (e == text.size())
            break;
        start = e + 1;
    }
    Program p = std::move(ps.prog);
    p.lineCount = line;
    plan(p, limits);
    bool first = true;
    for (const auto &m : p.moves) {
        const double len = std::sqrt((m.to.x - m.from.x) * (m.to.x - m.from.x) + (m.to.y - m.from.y) * (m.to.y - m.from.y)
                                     + (m.to.z - m.from.z) * (m.to.z - m.from.z));
        if (m.kind == MoveKind::Rapid)
            p.rapidLength += len;
        else
            p.feedLength += len;
        if (m.cutting())
            p.cutLength += len;
        if (first) {
            p.minX = p.maxX = m.to.x;
            p.minY = p.maxY = m.to.y;
            p.minZ = p.maxZ = m.to.z;
            first = false;
        }
        p.minX = std::min(p.minX, m.to.x);
        p.maxX = std::max(p.maxX, m.to.x);
        p.minY = std::min(p.minY, m.to.y);
        p.maxY = std::max(p.maxY, m.to.y);
        p.minZ = std::min(p.minZ, m.to.z);
        p.maxZ = std::max(p.maxZ, m.to.z);
    }
    p.hasBounds = !first;
    bool hasEnd = false;
    for (const auto &e : p.events)
        hasEnd |= e.kind == EventKind::End;
    if (!p.moves.empty() && !hasEnd)
        p.diagnostics.push_back({Severity::Info, 0, "El programa no termina con M2/M30"});
    return p;
}

cam::Point3 Program::positionAt(double t, size_t *moveIndex) const
{
    if (moves.empty()) {
        if (moveIndex)
            *moveIndex = 0;
        return {0, 0, 0};
    }
    auto it = std::lower_bound(moves.begin(), moves.end(), t, [](const Move &m, double v) { return m.t1 < v; });
    if (it == moves.end()) {
        if (moveIndex)
            *moveIndex = moves.size() - 1;
        return moves.back().to;
    }
    if (moveIndex)
        *moveIndex = static_cast<size_t>(it - moves.begin());
    const Move &m = *it;
    if (t <= m.t0 || m.t1 - m.t0 < 1e-12)
        return t <= m.t0 ? m.from : m.to;
    const double f = (t - m.t0) / (m.t1 - m.t0);
    return {m.from.x + (m.to.x - m.from.x) * f, m.from.y + (m.to.y - m.from.y) * f, m.from.z + (m.to.z - m.from.z) * f};
}

// ---------------------------------------------------------------------------
std::string asciiComment(const std::string &s)
{
    static const std::map<std::string, std::string> rep = {
        {"á", "a"}, {"é", "e"}, {"í", "i"}, {"ó", "o"}, {"ú", "u"}, {"ü", "u"}, {"ñ", "n"},
        {"Á", "A"}, {"É", "E"}, {"Í", "I"}, {"Ó", "O"}, {"Ú", "U"}, {"Ü", "U"}, {"Ñ", "N"},
        {"à", "a"}, {"è", "e"}, {"ì", "i"}, {"ò", "o"}, {"ù", "u"}, {"ç", "c"},
        {"°", "deg"}, {"º", "o"}, {"ª", "a"}, {"Ø", "D"}, {"ø", "D"}, {"«", "'"}, {"»", "'"},
        {"“", "'"}, {"”", "'"}, {"‘", "'"}, {"’", "'"}, {"—", "-"}, {"–", "-"}, {"→", "->"},
        {"×", "x"}, {"µ", "u"}, {"²", "2"}, {"³", "3"}, {"±", "+/-"}, {"…", "..."}, {"¿", ""}, {"¡", ""},
        {"⟲", ""}, {"⟳", ""}, {"⏸", ""},
    };
    std::string out;
    for (size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            char ch = static_cast<char>(c);
            if (ch == '(')
                ch = '[';
            else if (ch == ')')
                ch = ']';
            else if (ch == '\n' || ch == '\r' || ch == '\t')
                ch = ' ';
            out.push_back(ch);
            ++i;
            continue;
        }
        size_t len = (c >= 0xF0) ? 4 : (c >= 0xE0) ? 3 : (c >= 0xC0) ? 2 : 1;
        len = std::min(len, s.size() - i);
        const std::string ch = s.substr(i, len);
        auto it = rep.find(ch);
        out += it != rep.end() ? it->second : std::string("?");
        i += len;
    }
    return out;
}

std::string formatNumber(double v, int decimals)
{
    char b[64];
    std::snprintf(b, sizeof b, "%.*f", decimals, v);
    std::string s = b;
    if (s.find('.') != std::string::npos) {
        while (!s.empty() && s.back() == '0')
            s.pop_back();
        if (!s.empty() && s.back() == '.')
            s.pop_back();
    }
    if (s == "-0" || s.empty())
        s = "0";
    return s;
}

std::string formatDuration(double seconds)
{
    const long s = std::lround(std::max(0.0, seconds));
    char b[64];
    if (s >= 3600)
        std::snprintf(b, sizeof b, "%ld h %02ld min", s / 3600, (s % 3600) / 60);
    else if (s >= 60)
        std::snprintf(b, sizeof b, "%ld min %02ld s", s / 60, s % 60);
    else
        std::snprintf(b, sizeof b, "%ld s", s);
    return b;
}

} // namespace adza::gcode
