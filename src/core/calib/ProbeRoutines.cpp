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
        if (!failed_) {
            r_.diagnostics.push_back({Severity::Error, 0, where_.empty() ? m : where_ + ": " + m});
            if (c_.point && failIndex_ >= 0)
                c_.point(failIndex_, PointState::Failed, pos_.x, pos_.y);
        }
        failed_ = true;
        return false;
    }
    /// Paso en curso (prefijo de los errores) y punto al que se atribuye un fallo.
    void setWhere(const std::string &w, int pointIndex)
    {
        where_ = w;
        failIndex_ = pointIndex;
    }
    void point(int index, PointState s, double x, double y)
    {
        if (c_.point)
            c_.point(index, s, x, y);
    }
    void warn(const std::string &m) { r_.diagnostics.push_back({Severity::Warning, 0, m}); }
    void info(const std::string &m) { r_.diagnostics.push_back({Severity::Info, 0, m}); }
    void progress(double f, const std::string &m)
    {
        step_ = m;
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
        if (c_.command)
            c_.command(step_, l, rep.text, rep.ok);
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

    /// Movimiento vigilado (G38.3 a la velocidad de búsqueda): se detiene si toca algo. 1 =
    /// tocó (queda ahí), 0 = llegó sin tocar, -1 = error. Para bajar junto al material o
    /// moverse a su lado: nunca con G0.
    int guarded(double dx, double dy, double dz)
    {
        if (std::fabs(dx) + std::fabs(dy) + std::fabs(dz) < 1e-6)
            return 0;
        GrblReply rep;
        if (!cmd("G91") || !cmd("G38.3" + axes(dx, dy, dz) + " F" + n4(c_.probe.seekFeed), &rep))
            return -1;
        if (!rep.probed) {
            fail("La respuesta de la sonda no trae la posición [PRB]");
            return -1;
        }
        pos_ = {rep.x, rep.y, rep.z};
        if (!cmd("G90"))
            return -1;
        return rep.contact ? 1 : 0;
    }

    /// Lo primero de cada rutina: sin suponer que el cero Z esté fijado, baja vigilando (G38.3)
    /// desde donde dejó la sonda el operador hasta tocar algo, como mucho `surfaceSearch` mm.
    /// Lo tocado puede ser la placa, el fondo de un agujero o la base junto a la placa: queda en
    /// `z`, y la rutina sube después lo bastante para salvar la placa entera
    /// (`liftOverBoard()`). Sin contacto se detiene sin moverse más.
    bool findSurfaceHere(double &z)
    {
        if (!cmd("G21") || !cmd("G90"))
            return false;
        const double down = std::clamp(c_.surfaceSearch, 1.0, 200.0);
        progress(0, "Buscando la superficie bajo la sonda");
        const int g = guarded(0, 0, -down);
        if (g < 0)
            return false;
        if (g == 0)
            return fail("La sonda bajó " + fmt(down, 1) + " mm desde donde estaba sin tocar nada: déjela encima de la "
                        "placa, a menos de esa distancia de la superficie, y vuelva a medir (el cero Z no se usa)");
        z = pos_.z;
        kxy_ = kz_ = true;
        r_.surfaceMeasured = true;
        r_.surfaceZ = z;
        return true;
    }
    /// Altura sobre lo tocado al empezar que salva la placa aunque se tocara el fondo de un
    /// agujero o la base junto a ella (espesor + 0,3 mm de taladrado en la base + `clearance`).
    double liftOverBoard(double clearance) const { return std::max(0.0, c_.boardThickness) + 0.3 + std::max(1.0, clearance); }
    /// Fija la superficie de referencia de la rutina (la medida de verdad, junto al punto).
    void setSurface(double z)
    {
        r_.surfaceMeasured = true;
        r_.surfaceZ = z;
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
    std::string step_, where_;
    int failIndex_ = -1;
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
    GridSpec spec;
    spec.x0 = p.x0, spec.y0 = p.y0, spec.x1 = p.x1, spec.y1 = p.y1, spec.nx = p.nx, spec.ny = p.ny;
    const std::vector<char> active = p.active.size() == static_cast<size_t>(p.nx) * p.ny ? p.active : std::vector<char>{};
    if (const std::string why = heightSelectionProblem(spec, active); !why.empty()) {
        P.fail(why);
        return r;
    }
    auto isOn = [&](int k) { return active.empty() || active[static_cast<size_t>(k)] != 0; };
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
    g.active = active;
    g.incomplete = true;   // hasta terminar: un mapa a medias nunca corrige nada
    // Punto de referencia: el elegido o, si no, el centro de la zona (las correcciones son relativas a él)
    g.refX = p.customReference ? p.refX : (p.x0 + p.x1) / 2;
    g.refY = p.customReference ? p.refY : (p.y0 + p.y1) / 2;
    int total = 0;
    for (int k = 0; k < p.nx * p.ny; ++k)
        total += isOn(k);

    // Sin suponer el cero Z: primero la superficie bajo la sonda, después el punto de referencia
    double z1 = 0;
    if (!P.findSurfaceHere(z1))
        return r;
    P.progress(0, "Punto de referencia");
    const double lift = P.liftOverBoard(p.clearance);
    if (!P.moveZ(z1 + lift) || !P.moveXY(g.refX, g.refY))
        return r;
    P3 hit;
    const int c0 = P.probe(0, 0, -1, lift + ctx.probe.maxTravel, hit);
    if (c0 < 0)
        return r;
    if (c0 == 0) {
        P.fail("La sonda no tocó la superficie en el punto de referencia (X " + fmt(g.refX, 2) + ", Y " + fmt(g.refY, 2)
               + ") aunque la encontró al empezar: ¿la referencia está fuera de la placa? Compruebe la zona y la pinza.");
        return r;
    }
    double zref = hit.z;
    P.setSurface(zref);
    if (p.setZeroAtReference && continuity) {
        // Ahora la sonda está 0,3 mm por encima del contacto
        if (!P.cmd(machine::grbl::setZ(P.position().z - hit.z)))
            return r;
        zref = 0;
        r.zeroSet = true;
    }
    for (int j = 0; j < p.ny; ++j)
        for (int i = 0; i < p.nx; ++i)
            if (isOn(j * p.nx + i))
                P.point(j * p.nx + i, PointState::Pending, g.x0 + i * g.dx, g.y0 + j * g.dy);
    double maxSeen = zref;
    int done = 0;
    for (int j = 0; j < p.ny; ++j) {
        for (int k = 0; k < p.nx; ++k) {
            const int i = (j % 2 == 0) ? k : p.nx - 1 - k;   // en zigzag
            if (!isOn(j * p.nx + i))
                continue;   // desactivado en la vista previa: no se mide
            const double x = g.x0 + i * g.dx, y = g.y0 + j * g.dy;
            P.progress(double(done) / total, "Punto " + std::to_string(done + 1) + " de " + std::to_string(total));
            P.setWhere("Mapa de alturas, punto " + std::to_string(done + 1) + " de " + std::to_string(total) + " (X "
                           + fmt(x, 2) + ", Y " + fmt(y, 2) + ")",
                       j * p.nx + i);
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
                P.point(static_cast<int>(idx), PointState::Measured, x, y);
            } else {
                g.z[idx] = zref;
                P.warn("Sin contacto en X " + fmt(x, 2) + ", Y " + fmt(y, 2) + " (¿agujero, borde o cobre retirado?)");
                P.point(static_cast<int>(idx), PointState::Failed, x, y);
            }
            ++done;
        }
    }
    P.setWhere("", -1);
    if (!P.moveZ(maxSeen + p.clearance))
        return r;
    if (g.scattered()) {
        g.prepareScattered();   // la altura sale de la triangulación de los puntos medidos
        P.info("Mapa con " + std::to_string(total) + " de " + std::to_string(p.nx * p.ny)
               + " puntos activos: entre ellos se interpola por triángulos");
    } else {
        g.fillInvalid();
    }
    P.progress(1, "Mapa terminado");
    P.info("Desnivel medido: " + fmt(g.maxZ() - g.minZ()) + " mm (de " + fmt(g.minZ()) + " a " + fmt(g.maxZ()) + " mm)");
    if (r.zeroSet)
        P.info("Cero Z fijado con la sonda de continuidad en el punto de referencia (X " + fmt(g.refX, 2) + ", Y "
               + fmt(g.refY, 2) + ").");
    else
        P.info("Fije el cero Z de la herramienta de corte en el punto de referencia (X " + fmt(g.refX, 2) + ", Y "
               + fmt(g.refY, 2) + "): las correcciones son relativas a él.");
    r.ok = !P.failed() && done == total;
    g.incomplete = !r.ok;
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
    if (p.contactDepth > 0) {
        // Poco por debajo de la superficie: la punta baja h + r (no hasta media placa)
        const double want = -(std::clamp(p.contactDepth, 0.3, 20.0) + rb);
        if (want > tip) {
            tip = want;
            rEff = rb;   // el centro de la bola queda bajo la superficie: toca en el ecuador
        }
    }
    const double tl = std::hypot(p.towardX, p.towardY);
    const double tx = tl > 1e-9 ? p.towardX / tl : 1, ty = tl > 1e-9 ? p.towardY / tl : 0;

    P.point(0, PointState::Pending, p.x, p.y);
    P.setWhere("Fiducial en X " + fmt(p.x, 2) + ", Y " + fmt(p.y, 2), 0);
    // 1) Superficie junto al agujero (la sonda 3D no tiene el cero de la fresa)
    P.progress(0, "Superficie junto al agujero");
    const double sx = p.x + tx * (p.diameter / 2 + rb + 1.5), sy = p.y + ty * (p.diameter / 2 + rb + 1.5);
    // Sin suponer el cero Z: se baja vigilando desde donde está la sonda (quizá sobre el mismo
    // agujero, y entonces toca la base), se sube lo que salva la placa y se va junto al agujero
    double z1 = 0;
    if (!P.findSurfaceHere(z1))
        return r;
    const double lift = P.liftOverBoard(p.clearance);
    if (!P.moveZ(z1 + lift) || !P.moveXY(sx, sy))
        return r;
    P3 hit;
    int c = P.probe(0, 0, -1, lift + ctx.probe.maxTravel, hit);
    if (c <= 0) {
        if (c == 0)
            P.fail("No se encontró la superficie junto al agujero");
        return r;
    }
    const double zs = hit.z, travel = zs + p.clearance;
    P.setSurface(zs);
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
            // La bola puede haber bajado hasta a R − r del centro: la pared puede estar a 2R − r − rEff
            c = P.probe(ux, uy, 0, (pass == 0 ? p.diameter - rb : p.diameter / 2) - rEff + 1.0, hit);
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
    P.point(0, PointState::Measured, cx, cy);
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
double edgeExpectedDeviation(const EdgeSettings &s)
{
    // Entre el primer punto de un borde y el último (el tramo más largo manda)
    double span = 0;
    for (int e : s.edgeList()) {
        double a, b;
        edgeRange(s, e, a, b);
        span = std::max(span, b - a);
    }
    return span * std::tan(std::clamp(s.maxAngleDeg, 0.0, 10.0) * kPi / 180);
}

double edgeRequiredRetreat(const EdgeSettings &s, double toolRadius)
{
    return std::max(0.0, toolRadius) + edgeExpectedDeviation(s) + 2.0;
}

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
    for (int e : s.edgeList()) {
        double a, b;
        edgeRange(s, e, a, b);
        if (b - a < 2) {
            P.fail(s.spans[e].points > 0 ? "El tramo que se mide en un borde es demasiado corto (menos de 2 mm): amplíelo"
                                         : "La placa es demasiado pequeña para medir sus bordes a más de " + fmt(cc, 1)
                                               + " mm de las esquinas: reduzca esa distancia o use fiduciales");
            return r;
        }
    }
    double tip, rEff;
    if (!wallProbeDepth(rb, ctx.boardThickness, tip, rEff)) {
        P.fail("La bola es demasiado grande para el espesor de la placa");
        return r;
    }
    // Los puntos que no vuelven a buscar el canto bajan a la misma distancia que el primero: si
    // la pieza está girada, el canto se acerca a lo largo del borde. La distancia de salida debe
    // cubrir el radio de lo que va montado + esa desviación + 2 mm (antes, con 1 mm, la bola caía
    // sobre el material en bordes largos)
    const double deviation = edgeExpectedDeviation(s);
    const double need = edgeRequiredRetreat(s, rb);
    if (s.retreat > 0 && s.retreat + 1e-9 < need) {
        P.fail("La retirada del canto (distancia de salida) es de " + fmt(s.retreat, 2) + " mm y hacen falta al menos "
               + fmt(need, 2) + " mm: radio de la sonda " + fmt(rb, 2) + " + desviación esperada del canto " + fmt(deviation, 2)
               + " (giro de hasta " + fmt(s.maxAngleDeg, 1) + "°) + 2 mm");
        return r;
    }
    const double step = std::clamp(s.step, 0.2, 5.0);
    const double inset = std::max(s.inset, rb + 1.0);
    const double x0 = s.cornerX, y0 = s.cornerY, W = s.width, H = s.height;
    const auto edgeList = s.edgeList();
    const int edges = static_cast<int>(edgeList.size());
    if (const std::string why = edgeSelectionProblem(s); !why.empty()) {
        P.fail(why);
        return r;
    }
    const bool selection = s.active.size() == static_cast<size_t>(edgeFirstIndex(s, edges));
    auto isOn = [&](int index) { return !selection || s.active[static_cast<size_t>(index)] != 0; };
    // Puntos previstos (pendientes) sobre el canto nominal; los desactivados no se miden
    {
        const auto plan = edgePlanPoints(s);
        for (size_t k = 0; k < plan.size(); ++k)
            if (isOn(static_cast<int>(k)))
                P.point(static_cast<int>(k), PointState::Pending, plan[k].x, plan[k].y);
    }

    // Sin suponer el cero Z: la superficie bajo la sonda primero; después se mide de verdad en
    // el centro de la placa (lejos de las sujeciones)
    double z1 = 0;
    if (!P.findSurfaceHere(z1))
        return r;
    P.progress(0, "Superficie de la placa");
    const double lift = P.liftOverBoard(s.clearance);
    if (!P.moveZ(z1 + lift) || !P.moveXY(x0 + W / 2, y0 + H / 2))
        return r;
    P3 hit;
    int c = P.probe(0, 0, -1, lift + ctx.probe.maxTravel, hit);
    if (c <= 0) {
        if (c == 0)
            P.fail("No se encontró la placa en su centro: revise la esquina y las medidas");
        return r;
    }
    const double zs = hit.z, travel = zs + s.clearance;
    P.setSurface(zs);
    if (!P.moveZ(travel))
        return r;

    // Un punto del borde. Solo el primero de cada borde busca el canto: se baja en Z
    // avanzando hacia fuera hasta que ya no hay placa. Después la sonda se aleja del
    // canto (`retreat`) antes de medir de lado: así no empieza ya en contacto. Los
    // puntos siguientes del mismo borde no vuelven a buscarlo: se alejan, se desplazan
    // a su coordenada y miden de lado a la misma distancia del canto. Junto al material
    // nunca se baja ni se avanza con G0: siempre con G38.3, que se detiene si toca.
    double edgeZ = zs;                  // superficie junto al borde
    geo::Point edgeOut{};               // posición exterior, a «retreat» del canto
    const double retreat = s.retreat > 0 ? s.retreat : need;
    constexpr double kApproach = 1.0;   // altura sobre la superficie desde la que se baja a buscar el canto
    auto depthText = [&](double z) { return fmt(std::max(0.0, zs - z), 2) + " mm bajo la superficie"; };
    auto edgePoint = [&](const std::string &edge, int index, int k, int n, double ax, double ay, double ox, double oy,
                         bool located, geo::Point &out) -> bool {
        const std::string tag = edge + ", punto " + std::to_string(k + 1) + " de " + std::to_string(n);
        P.setWhere(tag, index);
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
            // Se aleja del canto antes de medir de lado (vigilado: a esta altura hay sujeciones)
            spot = {px + ox * retreat, py + oy * retreat};
            edgeZ = zc;
            edgeOut = spot;
            const int g = P.guarded(spot.x - P.position().x, spot.y - P.position().y, 0);
            if (g < 0)
                return false;
            if (g == 1) {
                P.guarded(0, 0, travel - P.position().z);
                return P.fail("la sonda tocó algo al alejarse del canto en X " + fmt(P.position().x, 2) + ", Y "
                              + fmt(P.position().y, 2) + " (" + depthText(zc + tip) + "): ¿una sujeción?");
            }
        } else {
            // El borde ya está localizado: se aleja y se desplaza a la coordenada de este punto
            spot = {ox == 0 ? ax : edgeOut.x, oy == 0 ? ay : edgeOut.y};
            if (!P.moveXY(spot.x, spot.y))
                return false;
        }
        // De lado, la bola va a la profundidad de la punta (por debajo de la superficie). Se baja
        // con G38.3 a la velocidad de búsqueda: si encuentra material debajo, el canto está más
        // fuera de lo previsto y se detiene sin chocar
        const int g = P.guarded(0, 0, (zc + tip) - P.position().z);
        if (g < 0)
            return false;
        if (g == 1) {
            const P3 at = P.position();
            P.moveZ(travel);
            return P.fail("la sonda tocó material al bajar junto al canto en X " + fmt(at.x, 2) + ", Y " + fmt(at.y, 2)
                          + " (se detuvo a " + depthText(at.z) + "; iba a " + depthText(zc + tip)
                          + "): el canto está más fuera de lo previsto. Aumente la retirada del canto o el giro máximo "
                            "esperado, o revise la colocación de la pieza");
        }
        int cc = P.probe(-ox, -oy, 0, retreat + deviation + step + rb + 2.0, hit);
        if (cc < 0)
            return false;
        if (cc == 0) {
            P.moveZ(travel);
            return P.fail("No se tocó el canto de la placa en X " + fmt(spot.x, 2) + ", Y " + fmt(spot.y, 2) + " ("
                          + depthText(zc + tip) + ")");
        }
        out = {hit.x - ox * rEff, hit.y - oy * rEff};
        P.point(index, PointState::Measured, out.x, out.y);
        return P.moveZ(travel);
    };
    std::vector<geo::Point> top, right, bottom, left;
    auto frac = [&](int edge, int k) { return 0.05 + 0.9 * (edge + double(k) / edgePointCount(s, edgeList[static_cast<size_t>(edge)])) / edges; };
    // Cada borde: sus puntos activos en orden; el primero que se mide busca el canto
    struct EdgeRun1 {
        const char *name;
        int edge;
        std::vector<geo::Point> *out;
    };
    const EdgeRun1 order[4] = {{"Borde superior", 0, &top}, {"Borde derecho", 1, &right}, {"Borde inferior", 2, &bottom},
                               {"Borde izquierdo", 3, &left}};
    for (int e = 0; e < edges; ++e) {
        const auto &E = order[edgeList[static_cast<size_t>(e)]];
        const int n = edgePointCount(s, E.edge);
        double ra, rb2;
        edgeRange(s, E.edge, ra, rb2);
        auto at = [&](double a, double b, int k) { return n > 1 ? a + (b - a) * k / (n - 1) : (a + b) / 2; };
        bool located = false;
        for (int k = 0; k < n; ++k) {
            const int index = edgeFirstIndex(s, e) + k;
            if (!isOn(index))
                continue;
            P.progress(frac(e, k), std::string(E.name) + ": punto " + std::to_string(k + 1) + " de " + std::to_string(n));
            double ax = 0, ay = 0, ox = 0, oy = 0;
            switch (E.edge) {
            case 0: ax = at(ra, rb2, k), ay = y0 + H - inset, oy = 1; break;
            case 1: ax = x0 + W - inset, ay = at(ra, rb2, k), ox = 1; break;
            case 2: ax = at(rb2, ra, k), ay = y0 + inset, oy = -1; break;   // en sentido contrario (sin volver atrás)
            default: ax = x0 + inset, ay = at(ra, rb2, k), ox = -1; break;
            }
            geo::Point pt;
            if (!edgePoint(E.name, index, k, n, ax, ay, ox, oy, located, pt))
                return r;
            located = true;
            E.out->push_back(pt);
        }
    }
    P.setWhere("", -1);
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
    if (std::fabs(r.edges.angleDeg) > s.maxAngleDeg)
        P.warn("La pieza está girada " + fmt(r.edges.angleDeg, 2) + "°, más que el giro máximo esperado ("
               + fmt(s.maxAngleDeg, 1) + "°): suba ese valor antes de volver a medir");
    const double worstRms = std::max({r.edges.rmsTop, r.edges.rmsRight, r.edges.rmsBottom, r.edges.rmsLeft});
    if (worstRms > 0.05)
        P.warn("Los puntos de un borde no están alineados (desviación " + fmt(worstRms)
               + " mm): canto irregular o sucio");
    P.progress(1, "Bordes medidos");
    r.ok = !P.failed();
    return r;
}

} // namespace adza::calib
