// SPDX-License-Identifier: MIT
// Generadores de las operaciones de manufactura.
#include "Operation.h"

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>

namespace adza::cam {

using geo::Path;
using geo::Paths;
using geo::Point;
using tools::Tool;
using tools::ToolType;

namespace {

constexpr int kMaxPasses = 4000;   // límite de seguridad para bucles de offsets

std::string fmt(double v, int dec = 3)
{
    char b[32];
    std::snprintf(b, sizeof b, "%.*f", dec, v);
    return b;
}

void err(OperationResult &r, const std::string &m) { r.diagnostics.push_back({Severity::Error, 0, m}); }
void warn(OperationResult &r, const std::string &m) { r.diagnostics.push_back({Severity::Warning, 0, m}); }
void info(OperationResult &r, const std::string &m) { r.diagnostics.push_back({Severity::Info, 0, m}); }

double opDepth(const OperationSpec &s)
{
    return s.depth > 0 ? s.depth : s.tool.cutDepth;
}

/// Niveles de profundidad (negativos) hasta `total` con pasos `step`.
std::vector<double> depthLevels(double total, double step)
{
    std::vector<double> z;
    if (total <= 0)
        return {0.0};
    if (step <= 0)
        step = total;
    const int n = std::max(1, static_cast<int>(std::ceil(total / step - 1e-9)));
    for (int i = 1; i <= n; ++i)
        z.push_back(-std::min(total, i * total / n));   // pasos iguales
    return z;
}

CutChain chainFrom(const Path &p, double z, bool closed)
{
    CutChain c;
    c.closed = closed;
    c.pts.reserve(p.size());
    for (const auto &q : p)
        c.pts.push_back({q.x, q.y, z});
    return c;
}

/// Una sola cadena que recorre `path` en todos los niveles de profundidad sin
/// levantar la herramienta: en un lazo cerrado vuelve al punto de inicio y baja
/// en vertical al nivel siguiente; en una polilínea abierta va y vuelve.
CutChain stackLevels(const Path &path, const std::vector<double> &levels, bool closedLoop)
{
    CutChain c;
    c.closed = levels.size() == 1 && closedLoop;
    c.loopLevels = levels.size() > 1 && closedLoop ? static_cast<int>(levels.size()) : 0;
    bool forward = true;
    for (double z : levels) {
        if (closedLoop) {
            for (const auto &q : path)
                c.pts.push_back({q.x, q.y, z});
            if (levels.size() > 1)
                c.pts.push_back({path.front().x, path.front().y, z}); // cierra el lazo
        } else {
            if (forward)
                for (const auto &q : path)
                    c.pts.push_back({q.x, q.y, z});
            else
                for (auto it = path.rbegin(); it != path.rend(); ++it)
                    c.pts.push_back({it->x, it->y, z});
            forward = !forward;
        }
    }
    return c;
}

/// Distancia de `q` al contorno (polígono cerrado) `p`.
double distToLoop(const Path &p, const Point &q)
{
    double best = std::numeric_limits<double>::max();
    const size_t n = p.size();
    for (size_t i = 0; i < n; ++i) {
        const Point &a = p[i], &b = p[(i + 1) % n];
        const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
        const double t = l2 > 1e-18 ? std::clamp(((q.x - a.x) * dx + (q.y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
        best = std::min(best, std::hypot(a.x + t * dx - q.x, a.y + t * dy - q.y));
    }
    return best;
}

double distToPaths(const Paths &ps, const Point &q)
{
    double best = std::numeric_limits<double>::max();
    for (const auto &p : ps)
        best = std::min(best, distToLoop(p, q));
    return best;
}

/// El mismo contorno empezando por el punto más cercano a `q` (se inserta un vértice sobre el segmento).
Path loopStartingNear(const Path &p, const Point &q)
{
    const size_t n = p.size();
    if (n < 2)
        return p;
    double best = std::numeric_limits<double>::max(), bt = 0;
    size_t bi = 0;
    for (size_t i = 0; i < n; ++i) {
        const Point &a = p[i], &b = p[(i + 1) % n];
        const double dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
        const double t = l2 > 1e-18 ? std::clamp(((q.x - a.x) * dx + (q.y - a.y) * dy) / l2, 0.0, 1.0) : 0.0;
        const double d = std::hypot(a.x + t * dx - q.x, a.y + t * dy - q.y);
        if (d < best) {
            best = d;
            bi = i;
            bt = t;
        }
    }
    Path out;
    out.reserve(n + 1);
    size_t first = bi;
    if (bt > 1 - 1e-6) {
        first = (bi + 1) % n;
    } else if (bt >= 1e-6) {
        const Point &a = p[bi], &b = p[(bi + 1) % n];
        out.push_back(Point(a.x + bt * (b.x - a.x), a.y + bt * (b.y - a.y)));
        first = (bi + 1) % n;
    }
    for (size_t k = 0; k < n; ++k)
        out.push_back(p[(first + k) % n]);
    return out;
}

geo::BBox insetBox(const geo::BBox &b, double d);
Paths boxRegion(const geo::BBox &b);

/// Zona de cobre que ya retiraron las operaciones de fresa anteriores de la misma cara (su
/// resultado si está al día; si no, se vuelve a calcular). Solo cuentan los tramos que llegan
/// a la profundidad del cobre. `used` = cuántas operaciones anteriores aportan algo.
Paths clearedByPrior(const OperationSpec &s, const CamContext &ctx, int &used)
{
    used = 0;
    const double tol = std::max(0.002, ctx.arcTolerance);
    std::vector<Paths> parts;
    for (size_t k = 0; k < ctx.prior.size(); ++k) {
        const auto &p = ctx.prior[k];
        if (!p.spec.enabled || p.spec.side != s.side || !p.spec.tool.isMechanical())
            continue;
        if (p.spec.type != OperationType::Isolation && p.spec.type != OperationType::Clearing)
            continue;
        std::shared_ptr<const OperationResult> res = p.result;
        if (!res) {
            CamContext sub = ctx;
            sub.prior.assign(ctx.prior.begin(), ctx.prior.begin() + static_cast<long>(k));
            res = std::make_shared<OperationResult>(generateOperation(p.spec, sub));
        }
        if (!res->ok())
            continue;
        bool any = false;
        for (const auto &tp : res->toolpaths) {
            if (!tp.tool.isMechanical())
                continue;
            for (const auto &c : tp.chains) {
                const size_t n = c.pts.size();
                for (size_t i = 0; i + 1 < n + (c.closed && n > 2 ? 1 : 0); ++i) {
                    const auto &a = c.pts[i], &b = c.pts[(i + 1) % n];
                    const double depth = std::min(-a.z, -b.z);
                    if (depth < ctx.board.copperThickness - 1e-6)
                        continue;   // no llega a quitar el cobre
                    const double r = sweptRadius(tp.tool, depth);
                    if (r > 0) {
                        parts.push_back({geo::stadium(Point(a.x, a.y), Point(b.x, b.y), r, tol)});
                        any = true;
                    }
                }
            }
        }
        used += any;
    }
    return geo::uniteMany(std::move(parts));
}

/// Región donde puede estar el centro de la herramienta (radio `rad`) para que valga la pena
/// cortar: todo menos los puntos cuyo círculo cae entero dentro de lo ya despejado. Se da una
/// holgura de décimas de milímetro: la fresa fina sale al mismo borde que la gruesa y los
/// arcos se aproximan por cuerdas.
Paths keepRegionFor(const Paths &cleared, double rad, const geo::BBox &around, double tol)
{
    const double cover = std::max(0.01, 3 * tol);
    const Paths grown = geo::offsetRound(cleared, cover, tol);
    const Paths skip = geo::offsetRound(grown, -rad, tol);
    return geo::subtract(boxRegion(insetBox(around, -10)), skip);
}

double loopLength(const Path &p)
{
    if (p.size() < 2)
        return 0;
    return geo::length(p) + std::hypot(p.back().x - p.front().x, p.back().y - p.front().y);
}

/// Parte un contorno cerrado en los tramos que quedan dentro de `keep`. `whole` = se conserva
/// entero (sigue siendo un lazo cerrado). Los tramos de longitud insignificante se descartan.
std::vector<Path> keepPieces(const Path &loop, const Paths &keep, bool &whole)
{
    whole = false;
    Path open = loop;
    open.push_back(loop.front());
    auto pcs = geo::clipOpen({open}, keep);
    auto near = [](const Point &a, const Point &b) { return std::hypot(a.x - b.x, a.y - b.y) < 1e-6; };
    if (pcs.size() == 1 && near(pcs[0].front(), pcs[0].back()) && geo::length(pcs[0]) > geo::length(open) - 1e-3) {
        whole = true;
        return {};
    }
    // El lazo empezaba dentro de un tramo conservado: el final de uno y el principio de otro son el mismo
    for (size_t a = 0; a < pcs.size(); ++a) {
        for (size_t b = 0; b < pcs.size(); ++b) {
            if (a == b || !near(pcs[a].back(), loop.front()) || !near(pcs[b].front(), loop.front()))
                continue;
            pcs[a].insert(pcs[a].end(), pcs[b].begin() + 1, pcs[b].end());
            pcs.erase(pcs.begin() + static_cast<long>(b));
            a = pcs.size();   // sale de los dos bucles
            break;
        }
    }
    pcs.erase(std::remove_if(pcs.begin(), pcs.end(), [](const Path &q) { return q.size() < 2 || geo::length(q) < 0.02; }),
              pcs.end());
    return pcs;
}

/// Convierte contornos cerrados en cadenas recortadas por `allowed` (rectángulo
/// alineado con los ejes: se comprueba por caja para conservar los cerrados).
void addClippedContours(std::vector<CutChain> &out, const Paths &contours, const geo::BBox &allowed,
                        const Paths &allowedRegion, const std::vector<double> &levels, const Paths *keep = nullptr,
                        double *skipped = nullptr)
{
    for (const auto &c : contours) {
        if (c.size() < 2)
            continue;
        if (keep) {
            // Sin pasar por lo ya despejado (la región ya está dentro del material permitido)
            bool whole = false;
            const auto pcs = keepPieces(c, *keep, whole);
            if (whole) {
                out.push_back(stackLevels(c, levels, true));
            } else {
                double kept = 0;
                for (const auto &q : pcs) {
                    out.push_back(stackLevels(q, levels, false));
                    kept += geo::length(q);
                }
                if (skipped)
                    *skipped += std::max(0.0, loopLength(c) - kept);
            }
            continue;
        }
        const auto b = geo::bounds(c);
        if (b.minX >= allowed.minX && b.minY >= allowed.minY && b.maxX <= allowed.maxX && b.maxY <= allowed.maxY) {
            out.push_back(stackLevels(c, levels, true));
            continue;
        }
        Path open = c;
        open.push_back(c.front());
        for (const auto &piece : geo::clipOpen({open}, allowedRegion))
            if (piece.size() >= 2)
                out.push_back(stackLevels(piece, levels, false));
    }
}

geo::BBox insetBox(const geo::BBox &b, double d)
{
    geo::BBox r = b;
    r.minX += d;
    r.minY += d;
    r.maxX -= d;
    r.maxY -= d;
    r.valid = r.maxX > r.minX && r.maxY > r.minY;
    return r;
}

/// Elimina vértices redundantes dentro de la tolerancia (desviación ≤ tol/2).
Paths simplified(const Paths &p, double tol)
{
    return Clipper2Lib::SimplifyPaths(p, tol / 2, true);
}

Paths boxRegion(const geo::BBox &b)
{
    if (!b.valid)
        return {};
    return {Path{Point(b.minX, b.minY), Point(b.maxX, b.minY), Point(b.maxX, b.maxY), Point(b.minX, b.maxY)}};
}

/// Zonas donde dos islas de cobre distintas quedan a menos de `width`: la
/// herramienta no cabe entre ellas y el cobre quedaría unido.
Paths findConflicts(const Paths &copper, double width, size_t &pairs)
{
    pairs = 0;
    const auto islands = geo::splitIslands(copper);
    const double r = width / 2;
    struct Item {
        Paths grown;
        geo::BBox box;
    };
    std::vector<Item> items;
    items.reserve(islands.size());
    for (const auto &isl : islands) {
        Item it;
        it.grown = geo::offsetRound(isl, r, 0.01);
        it.box = geo::bounds(it.grown);
        items.push_back(std::move(it));
    }
    std::vector<size_t> order(items.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return items[a].box.minX < items[b].box.minX; });
    std::vector<Paths> found;
    for (size_t a = 0; a < order.size(); ++a) {
        const auto &A = items[order[a]];
        for (size_t b = a + 1; b < order.size(); ++b) {
            const auto &B = items[order[b]];
            if (B.box.minX > A.box.maxX)
                break;
            if (B.box.minY > A.box.maxY || B.box.maxY < A.box.minY)
                continue;
            Paths x = geo::intersect(A.grown, B.grown);
            if (std::fabs(geo::area(x)) > 1e-6) {
                found.push_back(std::move(x));
                if (++pairs >= 2000)
                    return geo::uniteMany(std::move(found));
            }
        }
    }
    return geo::uniteMany(std::move(found));
}

void reportConflicts(OperationResult &r, const Paths &copper, double width, const char *what)
{
    size_t pairs = 0;
    r.conflictRegions = findConflicts(copper, width, pairs);
    if (pairs > 0)
        warn(r, std::to_string(pairs) + " zona(s) donde " + what + " (ancho " + fmt(width)
                    + " mm) no cabe entre pistas o pads distintos: el cobre quedaría unido. "
                      "Use una herramienta más fina, menos profundidad (fresa en V) o revise el diseño. "
                      "Se marcan en rojo.");
}

/// Región límite: contorno de la placa o material.
Paths boundaryRegion(const CamContext &ctx, bool preferOutline, OperationResult &r)
{
    if (preferOutline && ctx.hasOutline)
        return ctx.outlineRegion;
    if (preferOutline)
        warn(r, "No hay contorno de placa: se usa el rectángulo del material como límite");
    return ctx.stockRegion();
}

// ---------------------------------------------------------------------------
// Aislamiento
// ---------------------------------------------------------------------------
class IsolationGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Isolation; }
    const char *displayName() const override { return "Aislamiento de pistas"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::VBit, ToolType::EndMill}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const Paths &copper = ctx.copper(s.side);
        if (copper.empty()) {
            err(r, "No hay cobre en la cara seleccionada (asigne la capa de cobre en Previsualización)");
            return r;
        }
        const double depth = opDepth(s);
        const double w = s.tool.effectiveWidthAt(depth);
        if (w <= 0) {
            err(r, "Ancho de corte nulo");
            return r;
        }
        const double rad = w / 2;
        const double step = w * (1 - std::clamp(s.overlap, 0.0, 0.9));
        const geo::BBox allowed = insetBox(ctx.board.stockRect(), rad);
        const Paths allowedRegion = boxRegion(allowed);
        if (!allowed.valid) {
            err(r, "El material es demasiado pequeño para esta herramienta");
            return r;
        }
        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name;
        const auto levels = depthLevels(depth, s.tool.stepDown);
        // Evitar pasadas innecesarias: se recortan los contornos por lo que ya despejó una operación anterior
        Paths keepRegion;
        bool skipping = false;
        int priorUsed = 0;
        double skippedLen = 0, totalLen = 0;
        if (s.skipCleared) {
            const Paths cleared = clearedByPrior(s, ctx, priorUsed);
            if (!cleared.empty()) {
                keepRegion = geo::intersect(allowedRegion, keepRegionFor(cleared, rad, ctx.board.stockRect(), ctx.arcTolerance));
                skipping = true;
            }
        }
        for (int k = 0; k < std::max(1, s.passes); ++k) {
            // + tolerancia de arco: los arcos se aproximan por cuerdas interiores;
            // así la herramienta nunca queda más cerca del cobre de lo calculado.
            const double d = rad + ctx.arcTolerance + k * step;
            const Paths contours = geo::offsetRound(copper, d, ctx.arcTolerance);
            if (skipping)
                for (const auto &c : contours)
                    totalLen += loopLength(c);
            addClippedContours(tp.chains, contours, allowed, allowedRegion, levels, skipping ? &keepRegion : nullptr,
                               &skippedLen);
        }
        if (s.skipCleared)
            info(r, skipping ? "Evitar pasadas innecesarias: se omiten " + fmt(skippedLen, 0) + " mm de " + fmt(totalLen, 0)
                                   + " mm de recorrido por zonas que ya despejaron " + std::to_string(priorUsed)
                                   + " operación(es) anterior(es)"
                             : "Evitar pasadas innecesarias: no hay operaciones de fresa anteriores en esta cara que hayan "
                               "retirado cobre; se recorre todo");
        orderChains(tp.chains, Point(ctx.board.stockOrigin.x, ctx.board.stockOrigin.y));
        info(r, "Ancho de corte " + fmt(w) + " mm a " + fmt(depth) + " mm de profundidad; aislamiento total "
                    + fmt(w + (std::max(1, s.passes) - 1) * step) + " mm por lado");
        reportConflicts(r, copper, w, "la herramienta");
        r.toolpaths.push_back(std::move(tp));
        return r;
    }
};

// ---------------------------------------------------------------------------
// Vaciado
// ---------------------------------------------------------------------------
class ClearingGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Clearing; }
    const char *displayName() const override { return "Vaciado de cobre"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::EndMill, ToolType::VBit}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const Paths &copper = ctx.copper(s.side);
        const double depth = opDepth(s);
        const double w = s.tool.effectiveWidthAt(depth);
        const double rad = w / 2;
        const double step = w * (1 - std::clamp(s.overlap, 0.0, 0.9));
        if (w <= 0 || step <= 0) {
            err(r, "Ancho de corte nulo");
            return r;
        }
        // Región a retirar dentro del límite y del material. Los centros de la
        // herramienta van a `rad` hacia dentro, así que el filo nunca sale de ella.
        const Paths bound = geo::intersect(boundaryRegion(ctx, s.boundary == ClearBoundary::Outline, r),
                                           ctx.stockRegion());
        const Paths keep = s.clearance > 0 ? geo::offsetRound(copper, s.clearance, ctx.arcTolerance) : copper;
        const Paths removal = geo::subtract(bound, keep);
        if (removal.empty()) {
            warn(r, "No hay cobre que retirar en la región seleccionada");
            return r;
        }
        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name;
        const auto levels = depthLevels(depth, s.tool.stepDown);
        const double tol = ctx.arcTolerance;
        // Anillos concéntricos. O_k = región de centros del anillo k; la
        // herramienta recorre su contorno y barre lo que está a ≤ rad de él.
        // Un punto a más de rad de profundidad dentro de O_k solo lo alcanza el
        // anillo k+1 si está a ≤ rad de O_{k+1}; lo que no, son "picos" donde los
        // anillos se encuentran: missed_k = offset(O_k, −rad) − offset(O_{k+1}, +rad).
        // Esos picos están dentro de la zona válida de centros, así que se
        // repasan siguiendo su propio contorno (y anillos interiores si son anchos).
        // El primer anillo (junto al cobre) se calcula directamente desde la
        // región, con margen de seguridad. Los siguientes se obtienen erosionando
        // el anterior un paso (la erosión con disco es componible) y
        // simplificando: los desplazamientos pequeños son baratos y la
        // simplificación evita que se acumulen vértices de los arcos.
        //
        // Orden: cada zona de cobre (isla de la región) se termina entera antes de pasar a
        // otra. Dentro de ella los anillos forman un árbol (cada anillo cuelga del anillo
        // más cercano del nivel anterior; los repasos, del anillo más cercano) y se recorre
        // en profundidad: una rama se termina antes de volver a la siguiente. Cada anillo
        // se empieza por el punto de su contorno más cercano a donde acabó el anterior.
        //
        // Evitar pasadas innecesarias: lo que falta por retirar tras las operaciones anteriores
        // se trata como una geometría nueva. Cada zona que queda (con un margen hacia lo ya
        // despejado, para que ese borde no frene a la herramienta) se vacía igual que una zona
        // normal: entera, antes de pasar a la siguiente.
        struct Ring {
            Path path;
            int parent = -1;
            std::vector<int> kids;
        };
        const double d0 = rad + tol; // + tol: nunca más cerca del cobre de lo calculado
        Paths work = removal;
        Paths cleared;
        bool skipping = false;
        int priorUsed = 0;
        double needArea = 0;
        if (s.skipCleared) {
            cleared = clearedByPrior(s, ctx, priorUsed);
            if (!cleared.empty()) {
                skipping = true;
                const double cover = std::max(0.01, 3 * tol);
                // Lo que esta herramienta puede barrer menos lo ya despejado
                const Paths reach = geo::offsetRound(geo::offsetRound(removal, -d0, tol), rad, tol);
                Paths need = geo::subtract(reach, geo::offsetRound(cleared, cover, tol));
                // Sin las astillas más finas que 2·cover que dejan los redondeos entre las dos fresas
                need = geo::offsetRound(geo::offsetRound(need, -cover, tol), cover, tol);
                Paths kept;
                for (auto &isl : geo::splitIslands(need)) {
                    const double a = std::fabs(geo::area(isl));
                    if (a > 1e-3) {
                        needArea += a;
                        kept.insert(kept.end(), isl.begin(), isl.end());
                    }
                }
                // Cada centro que barre algo de lo que falta cabe en la zona ampliada 2·rad
                work = kept.empty() ? Paths{} : geo::intersect(removal, geo::offsetRound(kept, 2 * rad + 3 * tol, tol));
            }
        }
        if (work.empty()) {
            warn(r, "Evitar pasadas innecesarias: las operaciones anteriores ya retiraron todo el cobre que alcanza "
                    "esta herramienta; no queda nada que vaciar");
            return r;
        }
        int passes = 0, cleanups = 0;
        bool limitHit = false;
        Point cur(ctx.board.stockOrigin.x, ctx.board.stockOrigin.y);

        auto nearestIn = [&](const std::vector<Ring> &rings, const std::vector<int> &among, const Path &p) {
            int best = -1;
            double bd = std::numeric_limits<double>::max();
            for (int i : among) {
                const double d = distToLoop(rings[static_cast<size_t>(i)].path, p.front());
                if (d < bd) {
                    bd = d;
                    best = i;
                }
            }
            return best;
        };
        auto addRing = [&](std::vector<Ring> &rings, Path path, int parent) {
            Ring ring;
            ring.parent = parent;
            ring.path = std::move(path);
            rings.push_back(std::move(ring));
            const int id = static_cast<int>(rings.size()) - 1;
            if (parent >= 0)
                rings[static_cast<size_t>(parent)].kids.push_back(id);
            return id;
        };
        auto buildIsland = [&](const Paths &island) {
            std::vector<Ring> rings;
            std::vector<int> main, prev;
            std::vector<Paths> missed;
            Paths current = simplified(geo::offsetRound(island, -d0, tol), tol);
            int k = 0;
            for (; k < kMaxPasses && !current.empty(); ++k) {
                std::vector<int> level;
                for (const auto &c : current) {
                    if (c.size() < 2)
                        continue;
                    level.push_back(addRing(rings, c, prev.empty() ? -1 : nearestIn(rings, prev, c)));
                }
                main.insert(main.end(), level.begin(), level.end());
                prev = std::move(level);
                const Paths next = simplified(geo::offsetRound(current, -step, tol), tol);
                const Paths deep = geo::offsetRound(current, -rad, tol);
                if (!deep.empty()) {
                    Paths m = next.empty() ? deep : geo::subtract(deep, geo::offsetRound(next, rad, tol));
                    if (!m.empty())
                        missed.push_back(std::move(m));
                }
                current = next;
            }
            passes += k;
            limitHit |= k >= kMaxPasses;
            for (const auto &m : missed) {
                for (auto &isl : geo::splitIslands(m)) {
                    if (std::fabs(geo::area(isl)) <= 1e-4)
                        continue;
                    Paths ringC = isl;
                    std::vector<int> before;
                    for (int j = 0; j < kMaxPasses && !ringC.empty(); ++j) {
                        std::vector<int> level;
                        for (const auto &c : ringC) {
                            if (c.size() < 2)
                                continue;
                            const int par = j == 0 ? nearestIn(rings, main, c) : nearestIn(rings, before, c);
                            level.push_back(addRing(rings, c, par));
                        }
                        before = std::move(level);
                        ringC = geo::offsetRound(ringC, -step, tol);
                        if (before.empty())
                            break;
                    }
                    ++cleanups;
                }
            }
            return rings;
        };
        auto emit = [&](const Ring &ring) {
            const Path entry = loopStartingNear(ring.path, cur);
            tp.chains.push_back(stackLevels(entry, levels, true));
            cur = entry.front();
        };
        // Una rama sin bifurcaciones (cada anillo con un solo hijo hasta el último) se puede
        // recorrer desde cualquiera de sus dos extremos: se entra por el más cercano. Así, al
        // terminar una rama se sale cerca de la siguiente en lugar de volver al otro extremo.
        std::vector<int> leafOf;   // último anillo de la rama lineal que empieza en cada anillo (−1: se bifurca)
        auto pickNearest = [&](const std::vector<Ring> &rings, std::vector<int> &pool, bool &reversed) {
            size_t bi = 0;
            double bd = std::numeric_limits<double>::max();
            reversed = false;
            for (size_t i = 0; i < pool.size(); ++i) {
                const int id = pool[i];
                const double d = distToLoop(rings[static_cast<size_t>(id)].path, cur);
                if (d < bd) {
                    bd = d;
                    bi = i;
                    reversed = false;
                }
                const int leaf = leafOf[static_cast<size_t>(id)];
                if (leaf >= 0 && leaf != id) {
                    const double dl = distToLoop(rings[static_cast<size_t>(leaf)].path, cur);
                    if (dl < bd) {
                        bd = dl;
                        bi = i;
                        reversed = true;
                    }
                }
            }
            const int id = pool[bi];
            pool.erase(pool.begin() + static_cast<long>(bi));
            return id;
        };
        std::function<void(const std::vector<Ring> &, int, bool)> visit = [&](const std::vector<Ring> &rings, int id,
                                                                             bool reversed) {
            if (reversed) {
                std::vector<int> chain{id};
                while (!rings[static_cast<size_t>(chain.back())].kids.empty())
                    chain.push_back(rings[static_cast<size_t>(chain.back())].kids.front());
                for (auto it = chain.rbegin(); it != chain.rend(); ++it)
                    emit(rings[static_cast<size_t>(*it)]);
                return;
            }
            emit(rings[static_cast<size_t>(id)]);
            std::vector<int> kids = rings[static_cast<size_t>(id)].kids;
            while (!kids.empty()) {
                bool rev = false;
                const int next = pickNearest(rings, kids, rev);
                visit(rings, next, rev);
            }
        };

        std::vector<Paths> islands = geo::splitIslands(work);
        const size_t zones = islands.size();
        while (!islands.empty()) {
            size_t bi = 0;
            double bd = std::numeric_limits<double>::max();
            for (size_t i = 0; i < islands.size(); ++i) {
                const double d = distToPaths(islands[i], cur);
                if (d < bd) {
                    bd = d;
                    bi = i;
                }
            }
            const Paths island = std::move(islands[bi]);
            islands.erase(islands.begin() + static_cast<long>(bi));
            const std::vector<Ring> rings = buildIsland(island);
            leafOf.assign(rings.size(), -1);
            for (size_t i = rings.size(); i-- > 0;) {   // los hijos siempre van después del padre
                const auto &kids = rings[i].kids;
                if (kids.empty())
                    leafOf[i] = static_cast<int>(i);
                else if (kids.size() == 1)
                    leafOf[i] = leafOf[static_cast<size_t>(kids.front())];
            }
            std::vector<int> roots;
            for (size_t i = 0; i < rings.size(); ++i)
                if (rings[i].parent < 0)
                    roots.push_back(static_cast<int>(i));
            while (!roots.empty()) {
                bool rev = false;
                const int next = pickNearest(rings, roots, rev);
                visit(rings, next, rev);
            }
        }
        const int k = passes;
        if (s.skipCleared)
            info(r, skipping ? "Evitar pasadas innecesarias: quedan " + fmt(needArea, 2) + " mm² por retirar en "
                                   + std::to_string(zones) + " zona(s) tras lo que despejaron " + std::to_string(priorUsed)
                                   + " operación(es) anterior(es); cada zona se vacía entera antes de pasar a la siguiente"
                             : "Evitar pasadas innecesarias: no hay operaciones de fresa anteriores en esta cara que hayan "
                               "retirado cobre; se recorre todo");
        if (limitHit)
            warn(r, "Se alcanzó el límite de pasadas; revise el solapamiento");

        // Lo realmente inalcanzable: lo que no cubre ninguna posición válida de
        // la herramienta (apertura morfológica). Se ignora la franja de 2× la
        // tolerancia junto a los bordes, dejada a propósito por seguridad.
        const Paths centers = geo::offsetRound(removal, -(rad + tol), tol);
        const Paths reachable = geo::offsetRound(centers, rad + tol, tol);
        Paths residual = geo::subtract(geo::offsetRound(removal, -2 * tol, tol), reachable);
        if (skipping)
            residual = geo::subtract(residual, cleared);   // lo que alcanzó otra herramienta no queda
        Paths significant;
        double resArea = 0;
        for (auto &isl : geo::splitIslands(residual)) {
            const double a = std::fabs(geo::area(isl));
            if (a > 0.01) { // ignora restos menores de 0.01 mm²
                resArea += a;
                significant.insert(significant.end(), isl.begin(), isl.end());
            }
        }
        if (cleanups)
            info(r, std::to_string(cleanups) + " repaso(s) de limpieza donde se encuentran los anillos");
        r.residualRegions = significant;
        info(r, std::to_string(k) + " pasada(s) concéntricas; ancho de corte " + fmt(w) + " mm, paso " + fmt(step) + " mm");
        if (resArea > 0)
            warn(r, "Quedan " + fmt(resArea, 2) + " mm² de cobre sin retirar en zonas donde la herramienta no entra "
                    "(se marcan en naranja). Use una herramienta más fina o añada un aislamiento.");
        r.toolpaths.push_back(std::move(tp));
        return r;
    }
};

// ---------------------------------------------------------------------------
// Perforación
// ---------------------------------------------------------------------------
class DrillingGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Drilling; }
    const char *displayName() const override { return "Perforación"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::EndMill}; }
    bool requiresTool() const override { return false; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const double depth = ctx.board.thickness + std::max(0.0, s.breakthrough);
        std::vector<Tool> drills;
        for (const auto &t : ctx.library)
            if (t.type == ToolType::Drill && t.diameter > 0)
                drills.push_back(t);
        std::sort(drills.begin(), drills.end(), [](const Tool &a, const Tool &b) { return a.diameter < b.diameter; });

        std::map<std::string, Toolpath> byDrill;     // id → trayectoria
        Toolpath milled;                               // agujeros grandes y ranuras con fresa
        milled.tool = s.tool;
        std::map<long, int> missing;                   // diámetro en µm → cantidad
        int included = 0;
        const auto levels = s.hasTool ? depthLevels(depth, s.tool.stepDown) : std::vector<double>{};

        for (const auto &h : ctx.holes) {
            if ((h.plating == 1 && !s.includePlated) || (h.plating == 2 && !s.includeNonPlated))
                continue;
            ++included;
            const Tool *best = nullptr;
            for (const auto &d : drills)
                if (std::fabs(d.diameter - h.diameter) <= s.drillTolerance + 1e-9
                    && (!best || std::fabs(d.diameter - h.diameter) < std::fabs(best->diameter - h.diameter)))
                    best = &d;
            if (best) {
                auto &tp = byDrill[best->id];
                tp.tool = *best;
                tp.drills.push_back({h.pos, depth});
                continue;
            }
            // Agujero mayor que la fresa: fresado circular
            if (s.hasTool && s.tool.type == ToolType::EndMill && h.diameter / 2 - s.tool.diameter / 2 >= 0.02) {
                const double rr = h.diameter / 2 - s.tool.diameter / 2;
                milled.chains.push_back(stackLevels(geo::circle(h.pos, rr, ctx.arcTolerance), levels, true));
                continue;
            }
            missing[std::lround(h.diameter * 1000)]++;
        }
        // Ranuras
        int slotMissing = 0;
        for (const auto &sl : ctx.slotList) {
            if (s.hasTool && s.tool.type == ToolType::EndMill && sl.width + s.drillTolerance >= s.tool.diameter) {
                const double extra = (sl.width - s.tool.diameter) / 2;
                Paths paths;
                if (extra <= s.drillTolerance)
                    paths = {sl.path};
                else
                    paths = geo::offsetRound(geo::inflateOpenRound({sl.path}, sl.width / 2, ctx.arcTolerance),
                                             -s.tool.diameter / 2, ctx.arcTolerance);
                for (const auto &p : paths)
                    milled.chains.push_back(stackLevels(p, levels, extra > s.drillTolerance));
            } else {
                ++slotMissing;
            }
        }

        const Point start(ctx.board.stockOrigin.x, ctx.board.stockOrigin.y);
        for (auto &[id, tp] : byDrill) {
            orderDrills(tp.drills, start);
            tp.label = tp.tool.name + " (" + std::to_string(tp.drills.size()) + " agujeros)";
            r.toolpaths.push_back(std::move(tp));
        }
        if (!milled.chains.empty()) {
            orderChains(milled.chains, start);
            milled.label = s.tool.name + " (agujeros grandes y ranuras)";
            r.toolpaths.push_back(std::move(milled));
        }
        for (const auto &[um, n] : missing)
            err(r, "No hay broca para Ø " + fmt(um / 1000.0) + " mm (" + std::to_string(n)
                       + " agujero(s)); tolerancia ±" + fmt(s.drillTolerance) + " mm. Añada la broca a la biblioteca"
                       + (s.hasTool ? "." : " o elija una fresa para fresar los agujeros grandes."));
        if (slotMissing)
            err(r, std::to_string(slotMissing) + " ranura(s) sin fresa adecuada (elija una fresa recta no más ancha que la ranura)");
        if (included == 0 && ctx.slotList.empty())
            warn(r, "No hay taladros que perforar (importe el archivo Excellon o revise los filtros de metalizado)");
        info(r, "Profundidad " + fmt(depth) + " mm (placa " + fmt(ctx.board.thickness) + " + " + fmt(s.breakthrough)
                    + " mm). Use una base de sacrificio bajo la placa.");
        if (r.toolpaths.size() > 1)
            info(r, std::to_string(r.toolpaths.size()) + " herramientas: habrá cambios de herramienta con pausa");
        return r;
    }
};

// ---------------------------------------------------------------------------
// Contorneado
// ---------------------------------------------------------------------------
/// Aplica pestañas a un lazo cerrado: dentro de los tramos de pestaña la Z no
/// baja de `tabTop`.
std::vector<Point3> loopWithTabs(const Path &loop, double z, double tabTop,
                                 const std::vector<std::pair<double, double>> &spans)
{
    std::vector<Point3> out;
    Path pts = loop;
    pts.push_back(loop.front());
    auto inTab = [&](double d) {
        for (const auto &[a, b] : spans)
            if (d >= a && d <= b)
                return true;
        return false;
    };
    auto zAt = [&](double d) { return inTab(d) ? std::max(z, tabTop) : z; };
    double acc = 0;
    out.push_back({pts[0].x, pts[0].y, zAt(0)});
    for (size_t i = 1; i < pts.size(); ++i) {
        const Point a = pts[i - 1], b = pts[i];
        const double len = std::hypot(b.x - a.x, b.y - a.y);
        // Cortes por los bordes de pestaña que caen dentro del segmento
        std::vector<double> cuts;
        for (const auto &[sa, sb] : spans)
            for (double e : {sa, sb})
                if (e > acc && e < acc + len)
                    cuts.push_back(e);
        std::sort(cuts.begin(), cuts.end());
        for (double e : cuts) {
            const double t = (e - acc) / len;
            const Point p(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
            // Escalón vertical: Z antes y después del borde
            out.push_back({p.x, p.y, zAt(e - 1e-6)});
            out.push_back({p.x, p.y, zAt(e + 1e-6)});
        }
        acc += len;
        out.push_back({b.x, b.y, zAt(acc - 1e-9)});
    }
    return out;
}

/// Corte de lazos cerrados a través de toda la placa, con pestañas (compartido por el
/// contorneado y el corte del área de trabajo). `region` es la zona que se conserva.
void cutRegionThrough(const OperationSpec &s, const CamContext &ctx, const Paths &region, OperationResult &r,
                      const char *tooSmall)
{
        const double rad = s.tool.diameter / 2;
        const double total = ctx.board.thickness + std::max(0.0, s.breakthrough);
        const double off = s.contourSide == ContourSide::Outside ? rad : -rad;
        const Paths loops = geo::offsetRound(region, off, ctx.arcTolerance);
        if (loops.empty()) {
            err(r, tooSmall);
            return;
        }
        const auto levels = depthLevels(total, s.tool.stepDown);
        const double tabTop = -(ctx.board.thickness - s.tabHeight);
        const bool tabs = s.tabCount > 0 && s.tabHeight > 0 && s.tabHeight < ctx.board.thickness;

        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name;
        // Primero los recortes interiores (agujeros del contorno), después el exterior
        std::vector<Path> inner, outer;
        for (const auto &l : loops)
            (geo::area({l}) < 0 ? inner : outer).push_back(l);
        auto emit = [&](const Path &l, bool withTabs) {
            const double per = geo::length(l) + std::hypot(l.front().x - l.back().x, l.front().y - l.back().y);
            std::vector<std::pair<double, double>> spans;
            if (withTabs) {
                const double tw = s.tabWidth + s.tool.diameter;
                for (int i = 0; i < s.tabCount; ++i) {
                    const double c = per * (i + 0.5) / s.tabCount;
                    spans.push_back({c - tw / 2, c + tw / 2});
                }
            }
            // Todas las pasadas en una sola cadena: baja en vertical en el punto de
            // inicio al terminar cada vuelta (sin retraer la fresa).
            CutChain c;
            c.closed = false;
            for (double z : levels) {
                std::vector<Point3> lap = withTabs && z < tabTop ? loopWithTabs(l, z, tabTop, spans)
                                                                : stackLevels(l, {z, z}, true).pts;
                if (!(withTabs && z < tabTop))
                    lap.resize(l.size() + 1); // una vuelta cerrada
                c.pts.insert(c.pts.end(), lap.begin(), lap.end());
            }
            tp.chains.push_back(std::move(c));
        };
        for (const auto &l : inner)
            emit(l, false);
        for (const auto &l : outer)
            emit(l, tabs);
        if (!tabs)
            warn(r, "Sin pestañas: la placa quedará suelta en la última pasada y puede moverse o dañar la fresa. "
                    "Sujétela con cinta o tornillos.");
        else
            info(r, std::to_string(s.tabCount) + " pestaña(s) de " + fmt(s.tabWidth, 1) + " mm dejando "
                        + fmt(s.tabHeight, 2) + " mm de material");
        info(r, std::to_string(levels.size()) + " pasada(s) hasta " + fmt(total) + " mm; corte "
                    + (s.contourSide == ContourSide::Outside ? "por fuera" : "por dentro") + " de la línea");
    r.toolpaths.push_back(std::move(tp));
}

class ContourGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Contour; }
    const char *displayName() const override { return "Contorneado"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::EndMill}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        if (!ctx.hasOutline) {
            err(r, "No hay contorno de placa cerrado: asigne una capa como «Contorno de placa»");
            return r;
        }
        cutRegionThrough(s, ctx, ctx.outlineRegion, r, "La placa es más pequeña que la herramienta");
        return r;
    }
};

// ---------------------------------------------------------------------------
// Corte del área de trabajo: recorta el rectángulo de material bruto (pestaña
// Proyecto) de una placa grande o irregular, con esquinas redondeadas opcionales
// ---------------------------------------------------------------------------
class WorkAreaGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::WorkAreaCut; }
    const char *displayName() const override { return "Corte del área de trabajo"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::EndMill}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const auto b = ctx.board.stockRect();
        const double w = b.maxX - b.minX, h = b.maxY - b.minY;
        if (w <= 0 || h <= 0) {
            err(r, "El material bruto no tiene tamaño");
            return r;
        }
        const double radius = std::clamp(s.cornerRadius, 0.0, std::min(w, h) / 2);
        if (s.cornerRadius > radius + 1e-9)
            warn(r, "El radio de esquina se limita a " + fmt(radius, 2) + " mm (mitad del lado menor)");
        Path rect;
        if (radius < 1e-6) {
            rect = {{b.minX, b.minY}, {b.maxX, b.minY}, {b.maxX, b.maxY}, {b.minX, b.maxY}};
        } else {
            const double k = geo::kPi / 2;
            auto corner = [&](double cx, double cy, double a0) {
                const Path a = geo::arcPoints({cx, cy}, radius, a0, k, ctx.arcTolerance);
                rect.insert(rect.end(), a.begin(), a.end());
            };
            corner(b.maxX - radius, b.minY + radius, -k);      // inferior derecha
            corner(b.maxX - radius, b.maxY - radius, 0);       // superior derecha
            corner(b.minX + radius, b.maxY - radius, k);       // superior izquierda
            corner(b.minX + radius, b.minY + radius, 2 * k);   // inferior izquierda
        }
        info(r, "Área de trabajo " + fmt(w, 2) + " × " + fmt(h, 2) + " mm, esquinas "
                    + (radius < 1e-6 ? std::string("vivas") : "redondeadas de R " + fmt(radius, 2) + " mm"));
        // La fresa va por fuera del rectángulo: el área de trabajo conserva su tamaño exacto
        OperationSpec cs = s;
        cs.contourSide = ContourSide::Outside;
        cutRegionThrough(cs, ctx, {rect}, r, "Fresa inválida");
        return r;
    }
};

// ---------------------------------------------------------------------------
// Láser: exposición de la capa protectora
// ---------------------------------------------------------------------------
Paths rotated(const Paths &p, double deg)
{
    return geo::Transform2D::rotation(deg * geo::kPi / 180).apply(p);
}

class LaserGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::LaserExpose; }
    const char *displayName() const override { return "Exposición láser"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::Laser}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const Paths &copper = ctx.copper(s.side);
        const double spot = s.tool.tipDiameter;
        const double step = spot * (1 - std::clamp(s.overlap, 0.0, 0.9));
        if (spot <= 0 || step <= 0) {
            err(r, "Diámetro de punto nulo");
            return r;
        }
        const bool mask = s.laserPurpose == LaserPurpose::SolderMask;
        Paths openings;
        if (mask) {
            // Máscara antisoldante: se expone lo que en la capa de máscara son aberturas (pads)
            openings = ctx.mask(s.side);
            if (openings.empty()) {
                err(r, std::string("No hay capa de máscara antisoldante de la cara ")
                           + (s.side == board::MachiningSide::Top ? "superior" : "inferior")
                           + ": asígnela en Preparar (las aberturas de esa capa son los pads que se exponen)");
                return r;
            }
            if (std::fabs(s.maskExpansion) > 1e-9)
                openings = geo::offsetRound(openings, s.maskExpansion, ctx.arcTolerance);
        }
        const Paths bound = geo::intersect(boundaryRegion(ctx, true, r), ctx.stockRegion());
        // Los centros del punto quedan a spot/2 dentro del límite
        const Paths centerBound = geo::offsetRound(bound, -spot / 2, ctx.arcTolerance);
        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name;
        tp.repeat = std::max(1, s.tool.laserPasses);

        if (s.laserMode == LaserMode::Rings && !mask) {
            if (copper.empty()) {
                err(r, "No hay cobre en la cara seleccionada");
                return r;
            }
            for (int k = 0; k < std::max(1, s.laserRings); ++k) {
                const Paths ring = geo::offsetRound(copper, spot / 2 + ctx.arcTolerance + k * step, ctx.arcTolerance);
                for (const auto &c : ring) {
                    Path open = c;
                    open.push_back(c.front());
                    for (const auto &piece : geo::clipOpen({open}, centerBound))
                        tp.chains.push_back(chainFrom(piece, 0.0, false));
                }
            }
            orderChains(tp.chains, Point(ctx.board.stockOrigin.x, ctx.board.stockOrigin.y));
            reportConflicts(r, copper, spot, "el punto del láser");
            info(r, "Anillos de exposición: " + fmt(spot + (std::max(1, s.laserRings) - 1) * step) + " mm alrededor del cobre");
        } else {
            const Paths target = mask              ? geo::intersect(bound, openings)
                                 : s.laserInvert ? geo::intersect(bound, copper)
                                                 : geo::subtract(bound, copper);
            Paths expose = target;
            // El borde del punto no debe invadir lo que se protege
            expose = geo::offsetRound(expose, -(spot / 2 + ctx.arcTolerance), ctx.arcTolerance);
            if (expose.empty()) {
                warn(r, "No hay nada que exponer");
                return r;
            }
            // Orden: cada zona a exponer (isla) se termina entera antes de pasar a la siguiente
            // (la más cercana), en lugar de barrer toda la placa fila a fila. En cada isla,
            // primero el contorno (bordes nítidos) y después el relleno por líneas paralelas;
            // las líneas se encadenan siempre por el extremo más cercano (zigzag local).
            const double hatchRad = s.hatchAngleDeg * geo::kPi / 180;
            const auto gb = geo::bounds(rotated(expose, -s.hatchAngleDeg));   // rejilla de líneas común
            const double gy0 = gb.minY + step / 2;
            Point cur(ctx.board.stockOrigin.x, ctx.board.stockOrigin.y);
            std::vector<Paths> islands = geo::splitIslands(expose);
            while (!islands.empty()) {
                size_t bi = 0;
                double bd = std::numeric_limits<double>::max();
                for (size_t i = 0; i < islands.size(); ++i) {
                    const double d = distToPaths(islands[i], cur);
                    if (d < bd) {
                        bd = d;
                        bi = i;
                    }
                }
                const Paths isl = std::move(islands[bi]);
                islands.erase(islands.begin() + static_cast<long>(bi));
                std::vector<CutChain> part;
                for (const auto &c : isl)
                    if (c.size() >= 2)
                        part.push_back(chainFrom(c, 0.0, true));
                orderChains(part, cur);
                const Paths rot = rotated(isl, -s.hatchAngleDeg);
                const auto ib = geo::bounds(rot);
                Paths lines;
                const double yFirst = gy0 + std::ceil((ib.minY - gy0) / step - 1e-9) * step;
                for (double y = yFirst; y < ib.maxY; y += step)
                    lines.push_back({Point(ib.minX - 1, y), Point(ib.maxX + 1, y)});
                std::vector<CutChain> fill;
                for (auto &seg : geo::clipOpen(lines, rot))
                    if (seg.size() >= 2)
                        fill.push_back(chainFrom(geo::Transform2D::rotation(hatchRad).apply(seg), 0.0, false));
                if (!part.empty()) {
                    const auto &last = part.back().closed ? part.back().pts.front() : part.back().pts.back();
                    cur = Point(last.x, last.y);
                }
                orderChains(fill, cur);
                if (!fill.empty()) {
                    const auto &last = fill.back().pts.back();
                    cur = Point(last.x, last.y);
                }
                for (auto &c : part)
                    tp.chains.push_back(std::move(c));
                for (auto &c : fill)
                    tp.chains.push_back(std::move(c));
            }
            info(r, "Relleno con líneas cada " + fmt(step) + " mm (punto " + fmt(spot) + " mm, solapamiento "
                        + fmt(s.overlap * 100, 0) + " %)");
            // Restos sin exponer: zonas más estrechas que el punto
            const Paths &full = target;
            const Paths reach = geo::offsetRound(expose, spot / 2, ctx.arcTolerance);
            Paths missed;
            double a = 0;
            for (auto &isl : geo::splitIslands(geo::subtract(full, reach))) {
                const double ia = std::fabs(geo::area(isl));
                if (ia > 0.01) {
                    a += ia;
                    missed.insert(missed.end(), isl.begin(), isl.end());
                }
            }
            r.residualRegions = missed;
            if (a > 0)
                warn(r, mask ? "Quedan " + fmt(a, 2) + " mm² de pads sin exponer (aberturas o bordes más estrechos que el "
                               "punto del láser): ahí la máscara no se retira del todo. Se marcan en naranja. Use un punto "
                               "más fino o aumente la expansión."
                             : "Quedan " + fmt(a, 2) + " mm² sin exponer (separaciones más estrechas que el punto del "
                               "láser): ahí el cobre no se corroerá y podría quedar unido. Se marcan en naranja.");
        }
        if (mask)
            info(r, "Máscara antisoldante: se retira sobre " + std::to_string(geo::splitIslands(openings).size())
                        + " abertura(s) (pads) para poder soldar. Potencia " + fmt(s.tool.laserPower, 0) + " %, "
                        + std::to_string(tp.repeat) + " repetición(es); ajústela para quitar la máscara sin dañar el cobre.");
        else
            info(r, "El láser solo retira la capa protectora; el cobre se elimina después por corrosión química. "
                    "Potencia " + fmt(s.tool.laserPower, 0) + " %, " + std::to_string(tp.repeat) + " repetición(es).");
        r.toolpaths.push_back(std::move(tp));
        return r;
    }
};

// ---------------------------------------------------------------------------
// Agujero de referencia del láser
// ---------------------------------------------------------------------------
class LaserRefHoleGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::LaserRefHole; }
    const char *displayName() const override { return "Agujero de referencia del láser"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::Drill, ToolType::EndMill}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const Point p = laserRefHolePosition(s, ctx.board);
        const geo::BBox stock = ctx.board.stockRect();
        const double rad = s.tool.diameter / 2;
        if (p.x - rad < stock.minX || p.y - rad < stock.minY || p.x + rad > stock.maxX || p.y + rad > stock.maxY) {
            err(r, "El agujero queda fuera del material: indique su posición desde la esquina inferior izquierda");
            return r;
        }
        if (ctx.hasOutline && geo::area(geo::intersect(ctx.outlineRegion, {geo::circle(p, rad + 0.5, ctx.arcTolerance)}))
                                  > 1e-6)
            warn(r, "El agujero de referencia cae dentro de la placa (o a menos de 0,5 mm): muévalo a la zona sobrante");
        Toolpath tp;
        tp.tool = s.tool;
        tp.label = s.tool.name + " (referencia del láser)";
        tp.drills.push_back({p, ctx.board.thickness + std::max(0.0, s.breakthrough)});
        if (s.tool.diameter > 0.8)
            warn(r, "Agujero de " + fmt(s.tool.diameter, 2) + " mm: cuanto más pequeño, más preciso el centrado del "
                    "láser. Use la broca más fina que tenga.");
        info(r, "Agujero pasante de " + fmt(s.tool.diameter, 2) + " mm en X " + fmt(p.x, 2) + ", Y " + fmt(p.y, 2)
                    + " (colocado). Al montar el láser, centre el haz en él y pulse «Fijar el origen del láser aquí» "
                      "en la pausa.");
        r.toolpaths.push_back(std::move(tp));
        return r;
    }
};

// ---------------------------------------------------------------------------
// Agujeros fiduciales
// ---------------------------------------------------------------------------
class FiducialGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Fiducials; }
    const char *displayName() const override { return "Agujeros fiduciales"; }
    std::vector<ToolType> compatibleTools() const override { return {ToolType::Drill, ToolType::EndMill}; }

    OperationResult generate(const OperationSpec &s, const CamContext &ctx) const override
    {
        OperationResult r;
        const auto &f = ctx.fiducials;
        const int n = static_cast<int>(f.positions.size());
        if (n < board::kMinFiducials || n > board::kMaxFiducials) {
            err(r, "Defina 3 o 4 agujeros fiduciales en la sección «Fiduciales» de esta operación (ahora hay " + std::to_string(n) + ")");
            return r;
        }
        const double D = f.diameter;
        if (f.kind == board::FiducialKind::Wide && D < board::kWideFiducialMin - 1e-9) {
            err(r, "Los fiduciales anchos deben medir al menos " + fmt(board::kWideFiducialMin, 1)
                       + " mm para que entre la bola de la sonda 3D");
            return r;
        }
        const double depth = ctx.board.thickness + std::max(0.0, s.breakthrough);
        const Tool &t = s.tool;
        Toolpath tp;
        tp.tool = t;
        const bool plunge = std::fabs(t.diameter - D) <= s.drillTolerance + 1e-9;
        const bool mill = t.type == ToolType::EndMill && D / 2 - t.diameter / 2 >= 0.02;
        if (!plunge && !mill) {
            err(r, std::string(t.type == ToolType::Drill ? "La broca" : "La fresa") + " Ø " + fmt(t.diameter, 2)
                       + " mm no sirve para fiduciales de Ø " + fmt(D, 2) + " mm"
                       + (t.type == ToolType::Drill ? " (elija una broca de ese diámetro o una fresa más fina)"
                                                    : " (la fresa es más ancha que el agujero)"));
            return r;
        }
        const geo::BBox stock = ctx.board.stockRect();
        const auto levels = depthLevels(depth, t.stepDown);
        for (int i = 0; i < n; ++i) {
            const Point p = f.positions[static_cast<size_t>(i)];
            const std::string tag = "Fiducial " + std::to_string(i + 1) + ": ";
            if (p.x - D / 2 < stock.minX + 0.5 || p.y - D / 2 < stock.minY + 0.5 || p.x + D / 2 > stock.maxX - 0.5
                || p.y + D / 2 > stock.maxY - 0.5) {
                err(r, tag + "queda fuera del material o a menos de 0,5 mm del borde");
                continue;
            }
            const Paths hole = {geo::circle(p, D / 2 + 0.3, ctx.arcTolerance)};
            if (ctx.hasOutline && geo::area(geo::intersect(hole, ctx.outlineRegion)) > 1e-3)
                warn(r, tag + "cae dentro de la placa terminada (mejor en el margen del material)");
            for (auto side : {board::MachiningSide::Top, board::MachiningSide::Bottom})
                if (geo::area(geo::intersect(hole, ctx.copper(side))) > 1e-3) {
                    warn(r, tag + "toca cobre de la cara " + (side == board::MachiningSide::Top ? "superior" : "inferior"));
                    break;
                }
            if (plunge)
                tp.drills.push_back({p, depth});
            else
                tp.chains.push_back(stackLevels(geo::circle(p, D / 2 - t.diameter / 2, ctx.arcTolerance), levels, true));
        }
        if (!r.ok())
            return r;
        tp.label = t.name + " (" + std::to_string(n) + " fiduciales Ø " + fmt(D, 2) + ")";
        r.toolpaths.push_back(std::move(tp));
        info(r, f.kind == board::FiducialKind::Fine
                    ? "Fiduciales finos: se alinean a ojo (Dispositivo → Calibración → asignar coordenada)."
                    : "Fiduciales anchos: la sonda 3D mide su centro con 3 contactos (Dispositivo → Calibración).");
        info(r, "Taládrelos en la primera cara, antes de mover la placa: sirven de referencia para todo lo demás.");
        return r;
    }
};

// ---------------------------------------------------------------------------
// Pausa: no genera trayectorias; se registra para que tenga nombre y aparezca
// en el menú de operaciones como las demás.
// ---------------------------------------------------------------------------
class PauseGenerator : public OperationGenerator {
public:
    OperationType type() const override { return OperationType::Pause; }
    const char *displayName() const override { return "Pausa"; }
    std::vector<ToolType> compatibleTools() const override { return {}; }
    bool requiresTool() const override { return false; }
    OperationResult generate(const OperationSpec &, const CamContext &) const override { return {}; }
};

std::string pauseText(const ToolUse &prev, const ToolUse &next, bool tool, bool side, board::MachiningSide from,
                      board::MachiningSide to)
{
    auto sideName = [](board::MachiningSide s) { return s == board::MachiningSide::Top ? "superior" : "inferior"; };
    std::string m;
    if (side)
        m = std::string("Voltee la placa (cara ") + sideName(from) + " -> " + sideName(to)
            + ") y vuelva a registrarla.";
    if (tool) {
        if (!m.empty())
            m += " ";
        m += "Cambio de herramienta: retire «" + (prev.lastName.empty() ? std::string("?") : prev.lastName)
             + "» y monte «" + (next.firstName.empty() ? std::string("?") : next.firstName) + "».";
    }
    return m;
}

} // namespace

// ---------------------------------------------------------------------------
geo::Paths CamContext::stockRegion() const
{
    return boxRegion(board.stockRect());
}

const std::map<OperationType, std::unique_ptr<OperationGenerator>> &operationRegistry()
{
    static const auto reg = [] {
        std::map<OperationType, std::unique_ptr<OperationGenerator>> m;
        auto add = [&](std::unique_ptr<OperationGenerator> g) { m[g->type()] = std::move(g); };
        add(std::make_unique<IsolationGenerator>());
        add(std::make_unique<ClearingGenerator>());
        add(std::make_unique<DrillingGenerator>());
        add(std::make_unique<ContourGenerator>());
        add(std::make_unique<WorkAreaGenerator>());
        add(std::make_unique<LaserGenerator>());
        add(std::make_unique<PauseGenerator>());
        add(std::make_unique<FiducialGenerator>());
        add(std::make_unique<LaserRefHoleGenerator>());
        return m;
    }();
    return reg;
}

const OperationGenerator *generatorFor(OperationType t)
{
    const auto &reg = operationRegistry();
    auto it = reg.find(t);
    return it == reg.end() ? nullptr : it->second.get();
}

const char *operationTypeName(OperationType t)
{
    const auto *g = generatorFor(t);
    return g ? g->displayName() : "?";
}

bool isCompatible(OperationType op, ToolType tool)
{
    const auto *g = generatorFor(op);
    if (!g)
        return false;
    const auto v = g->compatibleTools();
    return std::find(v.begin(), v.end(), tool) != v.end();
}

OperationResult generateOperation(const OperationSpec &s, const CamContext &ctx)
{
    OperationResult r;
    const auto *g = generatorFor(s.type);
    if (!g) {
        err(r, "Tipo de operación desconocido");
        return r;
    }
    if (s.isPause())
        return r; // sin trayectorias ni validaciones geométricas
    if (!ctx.board.stockDefined) {
        err(r, "Defina el material bruto (pestaña Proyecto) antes de generar trayectorias");
        return r;
    }
    const bool needTool = g->requiresTool() || s.hasTool;
    if (needTool) {
        if (!isCompatible(s.type, s.tool.type)) {
            err(r, std::string("La herramienta «") + s.tool.name + "» (" + tools::toolTypeName(s.tool.type)
                       + ") no es compatible con " + g->displayName());
            return r;
        }
        for (const auto &d : tools::validate(s.tool, &ctx.machine))
            r.diagnostics.push_back({d.severity, 0, "Herramienta: " + d.message});
        if (!r.ok())
            return r;
    }
    if (s.tool.isMechanical() && needTool) {
        const double d = opDepth(s);
        if ((s.type == OperationType::Isolation || s.type == OperationType::Clearing) && d >= ctx.board.thickness) {
            err(r, "La profundidad (" + fmt(d) + " mm) atraviesa la placa (" + fmt(ctx.board.thickness) + " mm)");
            return r;
        }
        if ((s.type == OperationType::Isolation || s.type == OperationType::Clearing)
            && d < ctx.board.copperThickness)
            warn(r, "La profundidad (" + fmt(d) + " mm) es menor que el espesor del cobre (" + fmt(ctx.board.copperThickness)
                        + " mm): el cobre podría no cortarse del todo");
    }

    OperationResult g_r = g->generate(s, ctx);
    r.diagnostics.insert(r.diagnostics.end(), g_r.diagnostics.begin(), g_r.diagnostics.end());
    r.toolpaths = std::move(g_r.toolpaths);
    // Aislamiento y vaciado: tramos seguidos sin subir cuando el camino entre ellos
    // va por material que la operación retira de todos modos
    if (s.linkPaths && (s.type == OperationType::Isolation || s.type == OperationType::Clearing)) {
        LinkParams lp;
        lp.travelZ = s.travelZ > 0 ? s.travelZ : ctx.machine.safeZ;
        lp.rapidXY = ctx.machine.maxFeedXY;
        lp.rapidZ = ctx.machine.maxFeedZ;
        lp.accelXY = ctx.machine.accelXY;
        lp.accelZ = ctx.machine.accelZ;
        lp.arcTolerance = std::max(0.002, ctx.arcTolerance);
        int links = 0;
        for (auto &tp : r.toolpaths)
            links += linkChains(tp, lp);
        if (links > 0)
            info(r, std::to_string(links) + " tramo(s) enlazado(s) sin subir la herramienta (el camino va por material "
                                            "que se retira igualmente)");
    }
    if (s.travelZ > 0 && s.travelZ < 1.0 && s.tool.isMechanical())
        warn(r, "Altura de desplazamiento de " + fmt(s.travelZ, 2) + " mm: con la placa alabeada o con sujeciones "
                "la herramienta puede rozar. Compruébelo antes de cortar.");
    r.conflictRegions = std::move(g_r.conflictRegions);
    r.residualRegions = std::move(g_r.residualRegions);

    // --- Validación común: envolvente real dentro del material -------------
    const geo::BBox stock = ctx.board.stockRect();
    for (const auto &tp : r.toolpaths) {
        const double rad = tp.tool.type == ToolType::Drill ? tp.tool.diameter / 2
                                                            : sweptRadius(tp.tool, tp.maxDepth());
        const auto b = tp.bounds();
        if (!b.valid)
            continue;
        const bool outside = b.minX - rad < stock.minX - 1e-6 || b.minY - rad < stock.minY - 1e-6
                          || b.maxX + rad > stock.maxX + 1e-6 || b.maxY + rad > stock.maxY + 1e-6;
        if (outside && s.type != OperationType::WorkAreaCut) {   // el corte del área va por fuera a propósito
            Paths out = geo::subtract(sweptArea(tp, 0.01), ctx.stockRegion());
            if (std::fabs(geo::area(out)) > 1e-6) {
                r.outOfBounds.insert(r.outOfBounds.end(), out.begin(), out.end());
                err(r, "La envolvente de «" + tp.tool.name + "» sale del material (" + fmt(std::fabs(geo::area(out)), 2)
                           + " mm²): mueva el diseño, agrande el material o reduzca la operación");
            }
        }
        if (tp.tool.isMechanical() && tp.tool.fluteLength > 0 && tp.maxDepth() > tp.tool.fluteLength + 1e-9)
            err(r, "«" + tp.tool.name + "» corta más profundo (" + fmt(tp.maxDepth()) + " mm) que su longitud útil");
        auto st = computeStats(tp, s.travelZ > 0 ? s.travelZ : ctx.machine.safeZ, ctx.machine.maxFeedXY);
        r.stats.cutLength += st.cutLength;
        r.stats.rapidLength += st.rapidLength;
        r.stats.plunges += st.plunges;
        r.stats.drillCount += st.drillCount;
        r.stats.estimatedSeconds += st.estimatedSeconds;
    }
    if (r.toolpaths.empty() && r.ok())
        warn(r, "La operación no produjo trayectorias");
    return r;
}

Diagnostics checkSequence(const std::vector<OperationSpec> &ops)
{
    Diagnostics d;
    auto at = [](size_t i) { return "Paso " + std::to_string(i + 1) + ": "; };
    // Índices de las operaciones activas
    std::vector<size_t> act;
    for (size_t i = 0; i < ops.size(); ++i)
        if (ops[i].enabled && !ops[i].isPause())
            act.push_back(i);
    // 1) Contorneado: debe ir después de todo lo que se mecaniza con la placa
    //    sujeta a la mesa (la placa se suelta o queda solo con pestañas).
    for (size_t a = 0; a < act.size(); ++a) {
        const auto &op = ops[act[a]];
        if (op.type != OperationType::Contour)
            continue;
        for (size_t b = a + 1; b < act.size(); ++b) {
            const auto &later = ops[act[b]];
            if (later.type != OperationType::Contour) {
                d.push_back({Severity::Warning, 0,
                             at(act[a]) + "el contorneado va antes que «" + later.name + "» (paso "
                                 + std::to_string(act[b] + 1)
                                 + "). Tras contornear, la placa queda suelta o sujeta solo por pestañas: "
                                   "normalmente el contorneado es la última operación."});
                break;
            }
        }
    }
    // 1a) Agujero de referencia del láser: antes de las operaciones de láser (se usa al montarlo)
    for (size_t a = 0; a < act.size(); ++a)
        if (ops[act[a]].type == OperationType::LaserRefHole)
            for (size_t b = 0; b < a; ++b)
                if (ops[act[b]].type == OperationType::LaserExpose) {
                    d.push_back({Severity::Warning, 0,
                                 at(act[a]) + "el agujero de referencia del láser va después de «" + ops[act[b]].name
                                     + "»: taládrelo antes de montar el láser"});
                    break;
                }
    // 1b) Corte del área de trabajo: debe ir antes de todo lo demás (recorta el material bruto).
    for (size_t a = 1; a < act.size(); ++a)
        if (ops[act[a]].type == OperationType::WorkAreaCut && ops[act[a - 1]].type != OperationType::WorkAreaCut)
            d.push_back({Severity::Warning, 0,
                         at(act[a]) + "el corte del área de trabajo va después de otras operaciones. "
                                      "Normalmente es la primera: recorta del material bruto la zona donde se trabaja."});
    // 2) Cambios de cara: cada cambio implica voltear la placa y volver a registrarla.
    int flips = 0;
    for (size_t a = 1; a < act.size(); ++a)
        if (ops[act[a]].side != ops[act[a - 1]].side)
            ++flips;
    if (flips > 1)
        d.push_back({Severity::Warning, 0,
                     "La secuencia cambia de cara " + std::to_string(flips)
                         + " veces: cada cambio exige voltear y volver a registrar la placa. "
                           "Agrupe las operaciones de cada cara."});
    // 3) Perforación después del aislamiento de la misma cara: las rebabas de
    //    los taladros pueden levantar el cobre ya aislado (solo informativo).
    for (size_t a = 0; a < act.size(); ++a)
        for (size_t b = a + 1; b < act.size(); ++b)
            if (ops[act[a]].type == OperationType::Isolation && ops[act[b]].type == OperationType::Drilling
                && ops[act[a]].side == ops[act[b]].side) {
                d.push_back({Severity::Info, 0,
                             at(act[b]) + "la perforación va después del aislamiento: es válido, pero conviene "
                                          "repasar las rebabas antes de corroer o soldar."});
                a = act.size();
                break;
            }
    // 4) Láser y fresado de cobre en la misma cara: métodos alternativos.
    for (auto side : {board::MachiningSide::Top, board::MachiningSide::Bottom}) {
        bool laser = false, mill = false;
        for (size_t i : act) {
            if (ops[i].side != side)
                continue;
            laser |= ops[i].type == OperationType::LaserExpose;
            mill |= ops[i].type == OperationType::Isolation || ops[i].type == OperationType::Clearing;
        }
        if (laser && mill)
            d.push_back({Severity::Warning, 0,
                         std::string("La cara ") + (side == board::MachiningSide::Top ? "superior" : "inferior")
                             + " tiene exposición láser y fresado de cobre: normalmente se usa uno u otro método."});
    }
    // 5) Pausas al principio o al final, o seguidas: no hacen daño, pero sobran.
    {
        std::vector<size_t> en;
        for (size_t i = 0; i < ops.size(); ++i)
            if (ops[i].enabled)
                en.push_back(i);
        for (size_t k = 0; k < en.size(); ++k) {
            if (!ops[en[k]].isPause())
                continue;
            if (k == 0)
                d.push_back({Severity::Info, 0, at(en[k]) + "la secuencia empieza con una pausa (el programa se detendrá nada más empezar)"});
            else if (k + 1 == en.size())
                d.push_back({Severity::Info, 0, at(en[k]) + "la secuencia termina con una pausa"});
            else if (ops[en[k - 1]].isPause())
                d.push_back({Severity::Info, 0, at(en[k]) + "dos pausas seguidas"});
        }
    }
    bool anyWork = false;
    for (const auto &o : ops)
        anyWork |= !o.isPause();
    if (act.empty() && anyWork)
        d.push_back({Severity::Info, 0, "Todas las operaciones están desactivadas"});
    return d;
}

OperationSpec defaultSpec(OperationType t, const std::vector<Tool> &lib, board::MachiningSide side)
{
    OperationSpec s;
    s.id = tools::newToolId();
    s.type = t;
    s.side = side;
    s.name = operationTypeName(t);
    auto pick = [&](std::initializer_list<ToolType> types, double prefDia) -> bool {
        const Tool *best = nullptr;
        for (ToolType tt : types) {
            for (const auto &tool : lib)
                if (tool.type == tt
                    && (!best || std::fabs(tool.diameter - prefDia) < std::fabs(best->diameter - prefDia)))
                    best = &tool;
            if (best)
                break;
        }
        if (best) {
            // Valores de partida: la operación los guarda y luego puede cambiarlos sin tocar la herramienta
            s.tool = *best;
            s.hasTool = true;
            s.overlap = best->overlap;
            s.depth = best->cutDepth;
        }
        return best != nullptr;
    };
    switch (t) {
    case OperationType::Isolation: pick({ToolType::VBit, ToolType::EndMill}, 3.175); s.passes = 2; break;
    case OperationType::Clearing: pick({ToolType::EndMill, ToolType::VBit}, 0.8); break;
    case OperationType::Drilling: pick({ToolType::EndMill}, 0.8); break;
    case OperationType::Contour: pick({ToolType::EndMill}, 2.0); break;
    case OperationType::WorkAreaCut: pick({ToolType::EndMill}, 2.0); s.cornerRadius = 3.0; break;
    case OperationType::LaserExpose: pick({ToolType::Laser}, 0); s.overlap = 0.3; break;
    case OperationType::Fiducials: pick({ToolType::EndMill, ToolType::Drill}, 1.0); s.breakthrough = 0.3; break;
    case OperationType::LaserRefHole: pick({ToolType::Drill, ToolType::EndMill}, 0.0); s.breakthrough = 0.3; break;
    case OperationType::Pause:
        s.pauseMessage = "Pausa: revise la placa y pulse «Iniciar ciclo» para continuar.";
        break;
    }
    return s;
}

const char *laserPurposeName(LaserPurpose p)
{
    return p == LaserPurpose::SolderMask ? "Máscara antisoldante: exponer los pads" : "Corrosión: exponer la resina";
}

geo::Point laserRefHolePosition(const OperationSpec &s, const board::BoardSetup &b)
{
    const geo::BBox st = b.stockRect();
    return {st.minX + s.refHoleX, st.minY + s.refHoleY};
}

const char *pauseReasonName(PauseReason r)
{
    switch (r) {
    case PauseReason::Manual: return "Manual";
    case PauseReason::ToolChange: return "Cambio de herramienta";
    case PauseReason::SideChange: return "Cambio de cara";
    }
    return "?";
}

ToolUse toolUseOf(const OperationSpec &s, const OperationResult *r)
{
    ToolUse u;
    if (s.isPause())
        return u;
    if (r && !r->toolpaths.empty()) {
        u.firstKey = r->toolpaths.front().tool.id;
        u.firstName = r->toolpaths.front().tool.name;
        u.lastKey = r->toolpaths.back().tool.id;
        u.lastName = r->toolpaths.back().tool.name;
        return u;
    }
    if (s.type == OperationType::Drilling) {
        // Las brocas se eligen al generar; si hay fresa, se usa al final.
        u.firstName = "broca";
        if (s.hasTool) {
            u.lastName = s.tool.name;   // la fresa va después de las brocas, si se usa
        } else {
            u.lastName = "broca";
        }
        return u;                       // claves vacías = desconocidas
    }
    u.firstKey = u.lastKey = s.tool.id;
    u.firstName = u.lastName = s.tool.name;
    return u;
}

std::vector<OperationSpec> syncAutomaticPauses(const std::vector<OperationSpec> &ops, const std::vector<ToolUse> &uses,
                                               bool includeSideChanges)
{
    std::vector<OperationSpec> out;
    out.reserve(ops.size() + 4);
    auto isWork = [&](size_t i) { return ops[i].enabled && !ops[i].isPause(); };
    long prev = -1;             // índice de la última operación activa
    std::vector<size_t> gap;    // elementos desde `prev` (sin incluirla)
    auto flushGap = [&](bool keepAuto) {
        for (size_t g : gap)
            if (keepAuto || !(ops[g].isPause() && ops[g].automatic))
                out.push_back(ops[g]);
        gap.clear();
    };
    for (size_t i = 0; i < ops.size(); ++i) {
        if (!isWork(i)) {
            gap.push_back(i);
            continue;
        }
        if (prev < 0) {
            flushGap(false);    // nada que cambiar antes de la primera operación
        } else {
            const ToolUse &a = uses[static_cast<size_t>(prev)];
            const ToolUse &b = uses[i];
            const bool toolChange = a.lastKey.empty() || b.firstKey.empty() || a.lastKey != b.firstKey;
            const bool sideChange = includeSideChanges && ops[static_cast<size_t>(prev)].side != ops[i].side;
            bool manual = false;
            long existing = -1;
            for (size_t g : gap) {
                if (!ops[g].isPause())
                    continue;
                if (ops[g].automatic) {
                    if (existing < 0)
                        existing = static_cast<long>(g);   // se reutiliza (aunque esté desactivada)
                } else if (ops[g].enabled) {
                    manual = true;
                }
            }
            const bool need = (toolChange || sideChange) && !manual;
            // Se conservan los elementos del hueco salvo las pausas automáticas;
            // la necesaria va justo antes de la operación.
            flushGap(false);
            if (need) {
                OperationSpec p;
                if (existing >= 0) {
                    p = ops[static_cast<size_t>(existing)];
                    if (toolChange && p.pauseReason != PauseReason::ToolChange)
                        p.recalibrateZ = true;      // ahora también cambia la herramienta
                } else {
                    p.id = tools::newToolId();
                    p.type = OperationType::Pause;
                    p.automatic = true;
                    p.recalibrateZ = toolChange;
                }
                p.side = ops[i].side;
                p.pauseReason = toolChange ? PauseReason::ToolChange : PauseReason::SideChange;
                p.name = toolChange && sideChange ? "Pausa: volteo y cambio de herramienta"
                         : toolChange             ? "Pausa: cambio de herramienta"
                                                  : "Pausa: voltear la placa";
                p.pauseMessage = pauseText(a, b, toolChange, sideChange, ops[static_cast<size_t>(prev)].side, ops[i].side);
                out.push_back(std::move(p));
            }
        }
        out.push_back(ops[i]);
        prev = static_cast<long>(i);
    }
    flushGap(false);            // tras la última operación no hacen falta pausas automáticas
    return out;
}

} // namespace adza::cam
