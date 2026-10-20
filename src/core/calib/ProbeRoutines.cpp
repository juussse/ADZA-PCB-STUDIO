// SPDX-License-Identifier: MIT
#include "ProbeRoutines.h"

#include "../gcode/GcodeProgram.h"
#include "../machine/GrblCommands.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace adza::calib {

namespace {
constexpr double kPi = 3.14159265358979323846;

std::string n4(double v)
{
    return gcode::formatNumber(v, 4);
}

std::string fmt(double v, int dec = 3)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.*f", dec, v);
    std::string s = b;
    for (char &c : s)
        if (c == '.')
            c = ',';
    return s;
}

/// Altura inicial: la sonda 3D es más larga que la fresa (desfase del perfil).
double startHeight(const RoutineContext &c)
{
    return c.startZ + std::max(0.0, c.probe.zOffset);
}

struct P3 {
    double x = 0, y = 0, z = 0;
};

/// Envía órdenes, comprueba respuestas y lleva el registro.
class Prober {
public:
    Prober(RoutineContext &c, RoutineResult &r) : c_(c), r_(r), retract_(c.probe.retract) {}

    /// Subida tras el contacto antes de la medición precisa (la rutina puede fijar la suya).
    void setRetract(double mm) { retract_ = mm; }

    bool failed() const { return failed_; }
    bool fail(const std::string &m)
    {
        if (!failed_)
            r_.diagnostics.push_back({Severity::Error, 0, m});
        failed_ = true;
        return false;
    }
    void warn(const std::string &m) { r_.diagnostics.push_back({Severity::Warning, 0, m}); }
    void info(const std::string &m) { r_.diagnostics.push_back({Severity::Info, 0, m}); }
    void progress(double f, const std::string &m)
    {
        if (c_.progress)
            c_.progress(f, m);
    }

    bool cmd(const std::string &l, GrblReply *out = nullptr)
    {
        if (failed_)
            return false;
        if (c_.cancelled && c_.cancelled())
            return fail("Cancelado por el usuario");
        if (!c_.io)
            return fail("No hay conexión con la máquina");
        GrblReply rep = c_.io->send(l);
        r_.log.push_back("> " + l);
        r_.log.push_back("< " + rep.text);
        if (out)
            *out = rep;
        if (!rep.ok)
            return fail("GRBL respondió «" + rep.text + "» a «" + l + "»: rutina detenida");
        return true;
    }
    bool moveZ(double z)
    {
        if (!cmd("G90 G0 Z" + n4(z)))
            return false;
        pos_.z = z, kz_ = true;
        return true;
    }
    bool moveXY(double x, double y)
    {
        if (!cmd("G90 G0 X" + n4(x) + " Y" + n4(y)))
            return false;
        pos_.x = x, pos_.y = y, kxy_ = true;
        return true;
    }

    static std::string axes(double dx, double dy, double dz)
    {
        std::string s;
        if (std::fabs(dx) > 1e-9)
            s += " X" + n4(dx);
        if (std::fabs(dy) > 1e-9)
            s += " Y" + n4(dy);
        if (std::fabs(dz) > 1e-9)
            s += " Z" + n4(dz);
        return s;
    }

    /// Sondeo en la dirección unitaria u hasta `dist` mm. 1 = contacto (en
    /// `hit`, con la segunda aproximación lenta si `fine`), 0 = sin contacto,
    /// -1 = error. Tras el contacto se retira un poco para soltar la sonda.
    int probe(double ux, double uy, double uz, double dist, P3 &hit, bool fine = true)
    {
        const auto &p = c_.probe;
        GrblReply rep;
        const P3 start = pos_;
        const bool known = kxy_ && kz_;
        if (!cmd("G91"))
            return -1;
        if (!cmd("G38.3" + axes(ux * dist, uy * dist, uz * dist) + " F" + n4(p.seekFeed), &rep))
            return -1;
        if (!rep.probed) {
            fail("La respuesta de la sonda no trae la posición [PRB]");
            return -1;
        }
        if (!rep.contact) {
            pos_ = {rep.x, rep.y, rep.z};
            cmd("G90");
            return failed_ ? -1 : 0;
        }
        hit = {rep.x, rep.y, rep.z};
        // Al retroceder no se pasa del punto de partida (dentro de un agujero,
        // más allá estaría la pared contraria)
        const double travelled = known ? std::sqrt((hit.x - start.x) * (hit.x - start.x) + (hit.y - start.y) * (hit.y - start.y)
                                                   + (hit.z - start.z) * (hit.z - start.z))
                                       : dist;
        const double room = std::max(0.02, 0.8 * travelled);
        double back = std::min(std::clamp(retract_, 0.1, std::max(0.1, dist / 2)), room);
        if (fine) {
            if (!cmd("G0" + axes(-ux * back, -uy * back, -uz * back)))
                return -1;
            if (!cmd("G38.2" + axes(ux * back * 2, uy * back * 2, uz * back * 2) + " F" + n4(p.latchFeed), &rep))
                return -1;
            if (!rep.contact) {
                fail("La segunda aproximación no tocó: la sonda no es repetible");
                return -1;
            }
            hit = {rep.x, rep.y, rep.z};
        }
        // Soltar la sonda
        const double release = std::min(0.3, back);
        if (!cmd("G0" + axes(-ux * release, -uy * release, -uz * release)) || !cmd("G90"))
            return -1;
        pos_ = {hit.x - ux * release, hit.y - uy * release, hit.z - uz * release};
        return 1;
    }

    /// Posición tras la última orden (trabajo); se fija con un movimiento absoluto.
    const P3 &position() const { return pos_; }

private:
    RoutineContext &c_;
    RoutineResult &r_;
    bool failed_ = false;
    double retract_;
    P3 pos_;
    bool kxy_ = false, kz_ = false;
};
} // namespace

// ---------------------------------------------------------------------------
bool parsePrb(const std::string &text, double &x, double &y, double &z, bool &contact)
{
    const auto a = text.find("[PRB:");
    if (a == std::string::npos)
        return false;
    int c = 0;
    if (std::sscanf(text.c_str() + a, "[PRB:%lf,%lf,%lf:%d]", &x, &y, &z, &c) != 4)
        return false;
    contact = c != 0;
    return true;
}

GrblReply VirtualCncIO::send(const std::string &line)
{
    GrblReply r;
    r.text = cnc_.execute(line, r.ok);
    double x, y, z;
    bool contact;
    if (parsePrb(r.text, x, y, z, contact)) {
        r.probed = true;
        r.contact = contact;
        r.x = x - cnc_.wcoX();
        r.y = y - cnc_.wcoY();
        r.z = z - cnc_.wcoZ();
    }
    return r;
}

bool wallProbeDepth(double r, double T, double &tip, double &rEff)
{
    const double m = 0.15;
    const double lo = -T + m;     // la punta no baja hasta la base
    const double hi = -r - m;     // el centro de la bola queda bajo la superficie
    if (lo < hi) {
        tip = (lo + hi) / 2;
        rEff = r;
        return true;
    }
    tip = lo;
    const double hc = tip + r;    // altura del centro sobre la superficie
    if (hc >= 0.9 * r)
        return false;
    rEff = hc > 0 ? std::sqrt(r * r - hc * hc) : r;
    return true;
}

// ---------------------------------------------------------------------------
HeightMapRun probeHeightMap(RoutineContext &ctx, const HeightMapParams &p)
{
    HeightMapRun r;
    Prober P(ctx, r);
    P.setRetract(p.retract);
    if (p.nx < 2 || p.ny < 2 || p.x1 - p.x0 < 1 || p.y1 - p.y0 < 1) {
        P.fail("La zona del mapa debe tener al menos 2 × 2 puntos y 1 mm de lado");
        return r;
    }
    const bool continuity = ctx.probe.type == machine::ProbeType::Continuity;
    // Nunca se baja hasta la base: el límite queda por encima del fondo de la placa
    const double below = std::clamp(p.searchBelow, 0.2, std::max(0.2, ctx.boardThickness - 0.3));
    HeightGrid &g = r.grid;
    g.nx = p.nx, g.ny = p.ny;
    g.x0 = p.x0, g.y0 = p.y0;
    g.dx = (p.x1 - p.x0) / (p.nx - 1);
    g.dy = (p.y1 - p.y0) / (p.ny - 1);
    g.z.assign(static_cast<size_t>(p.nx) * p.ny, 0.0);
    g.valid.assign(g.z.size(), 0);
    // Punto de referencia: el elegido o, si no, el centro de la zona (las correcciones son relativas a él)
    g.refX = p.customReference ? p.refX : (p.x0 + p.x1) / 2;
    g.refY = p.customReference ? p.refY : (p.y0 + p.y1) / 2;
    const int total = p.nx * p.ny;

    P.progress(0, "Punto de referencia");
    if (!P.cmd("G21") || !P.cmd("G90") || !P.moveZ(startHeight(ctx)) || !P.moveXY(g.refX, g.refY))
        return r;
    P3 hit;
    const int c0 = P.probe(0, 0, -1, startHeight(ctx) + ctx.probe.maxTravel, hit);
    if (c0 < 0)
        return r;
    if (c0 == 0) {
        P.fail("La sonda no tocó la superficie en el punto de referencia (X " + fmt(g.refX, 2) + ", Y " + fmt(g.refY, 2)
               + "): fije antes un cero Z aproximado (a menos de " + fmt(ctx.probe.maxTravel, 1) + " mm) y compruebe la pinza.");
        return r;
    }
    double zref = hit.z;
    if (p.setZeroAtReference && continuity) {
        // Ahora la sonda está 0,3 mm por encima del contacto
        if (!P.cmd(machine::grbl::setZ(P.position().z - hit.z)))
            return r;
        zref = 0;
        r.zeroSet = true;
    }
    double maxSeen = zref;
    int done = 0;
    for (int j = 0; j < p.ny; ++j) {
        for (int k = 0; k < p.nx; ++k) {
            const int i = (j % 2 == 0) ? k : p.nx - 1 - k;   // en zigzag
            const double x = g.x0 + i * g.dx, y = g.y0 + j * g.dy;
            P.progress(double(done) / total, "Punto " + std::to_string(done + 1) + " de " + std::to_string(total));
            const double travel = maxSeen + p.clearance;
            if (!P.moveZ(travel) || !P.moveXY(x, y))
                return r;
            const int c = P.probe(0, 0, -1, travel - (zref - below), hit);
            if (c < 0)
                return r;
            const size_t idx = static_cast<size_t>(j) * p.nx + i;
            if (c == 1) {
                g.z[idx] = hit.z;
                g.valid[idx] = 1;
                maxSeen = std::max(maxSeen, hit.z);
            } else {
                g.z[idx] = zref;
                P.warn("Sin contacto en X " + fmt(x, 2) + ", Y " + fmt(y, 2) + " (¿agujero, borde o cobre retirado?)");
            }
            ++done;
        }
    }
    if (!P.moveZ(maxSeen + p.clearance))
        return r;
    g.fillInvalid();
    P.progress(1, "Mapa terminado");
    P.info("Desnivel medido: " + fmt(g.maxZ() - g.minZ()) + " mm (de " + fmt(g.minZ()) + " a " + fmt(g.maxZ()) + " mm)");
    if (r.zeroSet)
        P.info("Cero Z fijado con la sonda de continuidad en el punto de referencia (X " + fmt(g.refX, 2) + ", Y "
               + fmt(g.refY, 2) + ").");
    else
        P.info("Fije el cero Z de la herramienta de corte en el punto de referencia (X " + fmt(g.refX, 2) + ", Y "
               + fmt(g.refY, 2) + "): las correcciones son relativas a él.");
    r.ok = !P.failed();
    return r;
}

// ---------------------------------------------------------------------------
HoleRun probeHoleCenter(RoutineContext &ctx, const HoleParams &p)
{
    HoleRun r;
    Prober P(ctx, r);
    if (!ctx.probe.canMeasureXY()) {
        P.fail("Los fiduciales anchos se miden con la sonda 3D (la de continuidad no detecta el FR-4)");
        return r;
    }
    const double rb = ctx.probe.tipDiameter / 2;
    if (rb <= 0) {
        P.fail("Indique el diámetro de la bola de la sonda 3D en el perfil de máquina");
        return r;
    }
    if (p.diameter < 2 * rb + 0.4) {
        P.fail("La bola de la sonda (Ø " + fmt(2 * rb, 2) + " mm) no cabe con holgura en el agujero (Ø " + fmt(p.diameter, 2)
               + " mm): use fiduciales más anchos");
        return r;
    }
    double tip, rEff;
    if (!wallProbeDepth(rb, ctx.boardThickness, tip, rEff)) {
        P.fail("La bola es demasiado grande para el espesor de la placa");
        return r;
    }
    const double tl = std::hypot(p.towardX, p.towardY);
    const double tx = tl > 1e-9 ? p.towardX / tl : 1, ty = tl > 1e-9 ? p.towardY / tl : 0;

    // 1) Superficie junto al agujero (la sonda 3D no tiene el cero de la fresa)
    P.progress(0, "Superficie junto al agujero");
    const double sx = p.x + tx * (p.diameter / 2 + rb + 1.5), sy = p.y + ty * (p.diameter / 2 + rb + 1.5);
    if (!P.cmd("G21") || !P.cmd("G90") || !P.moveZ(startHeight(ctx)) || !P.moveXY(sx, sy))
        return r;
    P3 hit;
    int c = P.probe(0, 0, -1, startHeight(ctx) + ctx.probe.maxTravel + 20, hit);
    if (c <= 0) {
        if (c == 0)
            P.fail("No se encontró la superficie junto al agujero");
        return r;
    }
    const double zs = hit.z, travel = zs + p.clearance;
    if (!P.moveZ(travel) || !P.moveXY(p.x, p.y))
        return r;
    // 2) Bajar dentro del agujero. Si toca la superficie, no está encima: se
    //    busca alrededor en anillos (la bola entra si queda a menos de R − r del centro)
    P.progress(0.15, "Bajando dentro del agujero");
    const double fit = std::max(0.1, p.diameter / 2 - rb);
    const double stepR = std::max(0.1, 0.9 * fit);
    std::vector<geo::Point> cand = {geo::Point(p.x, p.y)};
    for (int k = 1; k * stepR <= p.searchRadius + 1e-9; ++k) {
        const double rr = k * stepR;
        const int m = std::max(6, static_cast<int>(std::ceil(2 * kPi * rr / stepR)));
        for (int q = 0; q < m; ++q)
            cand.push_back(geo::Point(p.x + rr * std::cos(2 * kPi * q / m), p.y + rr * std::sin(2 * kPi * q / m)));
    }
    double cx = p.x, cy = p.y;
    bool inside = false;
    for (size_t k = 0; k < cand.size() && !inside; ++k) {
        if (k > 0) {
            P.progress(0.15, "Buscando el agujero (" + std::to_string(k) + ")");
            if (!P.moveZ(travel) || !P.moveXY(cand[k].x, cand[k].y))
                return r;
        }
        c = P.probe(0, 0, -1, travel - (zs + tip), hit, false);
        if (c < 0)
            return r;
        if (c == 0) {
            inside = true;
            cx = cand[k].x, cy = cand[k].y;
        }
    }
    if (!inside) {
        P.moveZ(travel);
        P.fail("No se encontró el agujero a menos de " + fmt(p.searchRadius, 1) + " mm de X " + fmt(p.x, 2) + ", Y "
               + fmt(p.y, 2) + ": no está sobre el agujero. Acerque la sonda a mano y vuelva a medir.");
        return r;
    }
    if (std::hypot(cx - p.x, cy - p.y) > 1e-6)
        P.info("Agujero encontrado a " + fmt(std::hypot(cx - p.x, cy - p.y), 2) + " mm de la posición prevista");
    // 3) Tres contactos con la pared, dos pasadas
    const int passes = std::max(1, p.passes);
    for (int pass = 0; pass < passes; ++pass) {
        std::vector<geo::Point> pts;
        for (int k = 0; k < 3; ++k) {
            P.progress(0.2 + 0.75 * (pass * 3 + k) / (passes * 3.0),
                       "Pasada " + std::to_string(pass + 1) + ", contacto " + std::to_string(k + 1));
            const double a = (90 + 120 * k) * kPi / 180;
            const double ux = std::cos(a), uy = std::sin(a);
            c = P.probe(ux, uy, 0, p.diameter / 2 - rEff + 1.0, hit);
            if (c < 0)
                return r;
            if (c == 0) {
                P.moveZ(travel);
                P.fail("No se tocó la pared del agujero: ¿es más ancho de lo indicado (Ø " + fmt(p.diameter, 2) + " mm)?");
                return r;
            }
            pts.push_back({hit.x, hit.y});
            if (!P.moveXY(cx, cy))
                return r;
        }
        geo::Point cc;
        double rho;
        if (!circleFrom3(pts[0], pts[1], pts[2], cc, rho)) {
            P.fail("Los tres contactos están alineados: medición incorrecta");
            return r;
        }
        r.passShift = std::hypot(cc.x - cx, cc.y - cy);
        cx = cc.x, cy = cc.y;
        r.diameter = 2 * (rho + rEff);
        if (pass + 1 < passes && !P.moveXY(cx, cy))
            return r;
    }
    if (!P.moveZ(travel))
        return r;
    r.cx = cx, r.cy = cy;
    if (std::fabs(r.diameter - p.diameter) > 0.2)
        P.warn("El agujero mide Ø " + fmt(r.diameter) + " mm (nominal " + fmt(p.diameter, 2)
               + "): revise la broca o el diámetro de la bola en el perfil");
    if (passes > 1 && r.passShift > 0.05)
        P.warn("El centro cambió " + fmt(r.passShift) + " mm entre pasadas: la medida puede no ser repetible");
    P.info("Centro X " + fmt(cx) + ", Y " + fmt(cy) + "; Ø " + fmt(r.diameter) + " mm");
    P.progress(1, "Agujero medido");
    r.ok = !P.failed();
    return r;
}

// ---------------------------------------------------------------------------
EdgeRun probeEdges(RoutineContext &ctx, const EdgeSettings &s)
{
    EdgeRun r;
    Prober P(ctx, r);
    P.setRetract(s.retract);
    if (!ctx.probe.canMeasureXY()) {
        P.fail("Los bordes se miden con la sonda 3D (la de continuidad no detecta el canto de FR-4)");
        return r;
    }
    const double rb = ctx.probe.tipDiameter / 2;
    if (rb <= 0) {
        P.fail("Indique el diámetro de la bola de la sonda 3D en el perfil de máquina");
        return r;
    }
    // Los puntos van por el centro de cada borde, lejos de las esquinas (sujeciones)
    const double cc = std::max(0.0, s.cornerClearance);
    if (s.width - 2 * cc < 2 || s.height - 2 * cc < 2) {
        P.fail("La placa es demasiado pequeña para medir sus bordes a más de " + fmt(cc, 1)
               + " mm de las esquinas: reduzca esa distancia o use fiduciales");
        return r;
    }
    double tip, rEff;
    if (!wallProbeDepth(rb, ctx.boardThickness, tip, rEff)) {
        P.fail("La bola es demasiado grande para el espesor de la placa");
        return r;
    }
    const int n = std::clamp(s.pointsPerEdge, 2, 6);
    const double step = std::clamp(s.step, 0.2, 5.0);
    const double inset = std::max(s.inset, rb + 1.0);
    const double x0 = s.cornerX, y0 = s.cornerY, W = s.width, H = s.height;

    P.progress(0, "Superficie de la placa");
    // La superficie se mide en el centro de la placa (lejos de las sujeciones)
    if (!P.cmd("G21") || !P.cmd("G90") || !P.moveZ(startHeight(ctx)) || !P.moveXY(x0 + W / 2, y0 + H / 2))
        return r;
    P3 hit;
    int c = P.probe(0, 0, -1, startHeight(ctx) + ctx.probe.maxTravel + 20, hit);
    if (c <= 0) {
        if (c == 0)
            P.fail("No se encontró la placa en su centro: revise la esquina y las medidas");
        return r;
    }
    const double zs = hit.z, travel = zs + s.clearance;
    if (!P.moveZ(travel))
        return r;

    // Un punto del borde. Solo el primero de cada borde busca el canto: se baja en Z
    // avanzando hacia fuera hasta que ya no hay placa. Después la sonda se aleja del
    // canto (`retreat`) antes de medir de lado: así no empieza ya en contacto. Los
    // puntos siguientes del mismo borde no vuelven a buscarlo: se alejan, se desplazan
    // a su coordenada y miden de lado a la misma distancia del canto.
    int doneCount = 0;
    double edgeZ = zs;                  // superficie junto al borde
    geo::Point edgeOut{};               // posición exterior, a «retreat» del canto
    const double retreat = std::max(0.0, s.retreat);
    constexpr double kApproach = 1.0;   // altura sobre la superficie desde la que se baja a buscar el canto
    auto edgePoint = [&](double ax, double ay, double ox, double oy, bool located, geo::Point &out) -> bool {
        if (!P.moveZ(travel))
            return false;
        geo::Point spot;
        double zc = edgeZ;
        if (!located) {
            if (!P.moveXY(ax, ay))
                return false;
            int cc = P.probe(0, 0, -1, travel - (zs + tip), hit, false);
            if (cc < 0)
                return false;
            if (cc == 0) {
                P.moveZ(travel);
                return P.fail("No hay placa en X " + fmt(ax, 2) + ", Y " + fmt(ay, 2)
                              + ": revise la esquina inferior izquierda, el ancho y el alto");
            }
            // Altura de la superficie en este punto: referencia de las bajadas (si
            // se tomara la del último contacto, al rozar la esquina del canto cada
            // bajada sería más profunda hasta tocar la base)
            zc = hit.z;
            double px = ax, py = ay;
            const double limit = inset + s.maxSearch;
            double moved = 0;
            for (;;) {
                if (!P.moveZ(zc + kApproach))
                    return false;
                px += ox * step, py += oy * step, moved += step;
                if (moved > limit) {
                    P.moveZ(travel);
                    return P.fail("No se encontró el borde a menos de " + fmt(s.maxSearch, 1)
                                  + " mm del previsto: revise las medidas de la placa");
                }
                if (!P.moveXY(px, py))
                    return false;
                cc = P.probe(0, 0, -1, kApproach - tip, hit, false);
                if (cc < 0)
                    return false;
                if (cc == 0)
                    break;              // fuera de la placa, ya junto al canto
            }
            // Se aleja del canto antes de medir de lado
            spot = {px + ox * retreat, py + oy * retreat};
            edgeZ = zc;
            edgeOut = spot;
            if (!P.moveXY(spot.x, spot.y))
                return false;
        } else {
            // El borde ya está localizado: se aleja y se desplaza a la coordenada de este punto
            spot = {ox == 0 ? ax : edgeOut.x, oy == 0 ? ay : edgeOut.y};
            if (!P.moveXY(spot.x, spot.y))
                return false;
        }
        // De lado, la bola va a la profundidad de la punta (por debajo de la superficie)
        if (!P.moveZ(zc + tip))
            return false;
        int cc = P.probe(-ox, -oy, 0, retreat + step + rb + 2.0, hit);
        if (cc < 0)
            return false;
        if (cc == 0) {
            P.moveZ(travel);
            return P.fail("No se tocó el canto de la placa en X " + fmt(spot.x, 2) + ", Y " + fmt(spot.y, 2));
        }
        out = {hit.x - ox * rEff, hit.y - oy * rEff};
        ++doneCount;
        return P.moveZ(travel);
    };
    std::vector<geo::Point> top, right, bottom, left;
    auto at = [&](double a, double b, int k) { return n > 1 ? a + (b - a) * k / (n - 1) : (a + b) / 2; };
    const int edges = s.allEdges ? 4 : 2;
    auto frac = [&](int edge, int k) { return 0.05 + 0.9 * (edge + double(k) / n) / edges; };
    const double xa = x0 + cc, xb = x0 + W - cc;
    for (int k = 0; k < n; ++k) {
        P.progress(frac(0, k), "Borde superior: punto " + std::to_string(k + 1) + " de " + std::to_string(n));
        geo::Point e;
        if (!edgePoint(at(xa, xb, k), y0 + H - inset, 0, 1, k > 0, e))
            return r;
        top.push_back(e);
    }
    const double ya = y0 + cc, yb = y0 + H - cc;
    for (int k = 0; k < n; ++k) {
        P.progress(frac(1, k), "Borde derecho: punto " + std::to_string(k + 1) + " de " + std::to_string(n));
        geo::Point e;
        if (!edgePoint(x0 + W - inset, at(ya, yb, k), 1, 0, k > 0, e))
            return r;
        right.push_back(e);
    }
    if (s.allEdges) {
        // Los otros dos bordes, recorridos en sentido contrario (sin volver atrás)
        for (int k = 0; k < n; ++k) {
            P.progress(frac(2, k), "Borde inferior: punto " + std::to_string(k + 1) + " de " + std::to_string(n));
            geo::Point e;
            if (!edgePoint(at(xb, xa, k), y0 + inset, 0, -1, k > 0, e))
                return r;
            bottom.push_back(e);
        }
        for (int k = 0; k < n; ++k) {
            P.progress(frac(3, k), "Borde izquierdo: punto " + std::to_string(k + 1) + " de " + std::to_string(n));
            geo::Point e;
            if (!edgePoint(x0 + inset, at(ya, yb, k), -1, 0, k > 0, e))
                return r;
            left.push_back(e);
        }
    }
    std::string err;
    r.edges = solveEdges(top, right, bottom, left, W, H, &err);
    if (!r.edges.measured) {
        P.fail(err);
        return r;
    }
    if (r.edges.fourEdges())
        P.info("Medida real entre bordes opuestos: " + fmt(r.edges.measuredWidth) + " × " + fmt(r.edges.measuredHeight)
               + " mm (indicada " + fmt(W, 2) + " × " + fmt(H, 2) + " mm)");
    P.info("Giro " + fmt(r.edges.angleDeg, 3) + "°, esquina superior derecha X " + fmt(r.edges.corner.x) + ", Y "
           + fmt(r.edges.corner.y) + ", centro X " + fmt(r.edges.center.x) + ", Y " + fmt(r.edges.center.y));
    if (std::fabs(r.edges.squarenessDeg) > 0.3)
        P.warn("Los bordes no son perpendiculares (" + fmt(90 + r.edges.squarenessDeg, 2) + "°)");
    const double worstRms = std::max({r.edges.rmsTop, r.edges.rmsRight, r.edges.rmsBottom, r.edges.rmsLeft});
    if (worstRms > 0.05)
        P.warn("Los puntos de un borde no están alineados (desviación " + fmt(worstRms)
               + " mm): canto irregular o sucio");
    P.progress(1, "Bordes medidos");
    r.ok = !P.failed();
    return r;
}

} // namespace adza::calib
