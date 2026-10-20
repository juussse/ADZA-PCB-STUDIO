// SPDX-License-Identifier: MIT
#include "CamContextBuilder.h"

#include <cmath>

namespace adza::app {

using layers::LayerFunction;

geo::Paths outlineRegionFrom(const gerber::GerberLayer &g, int *openChains)
{
    geo::Paths strokes;
    for (const auto &s : g.strokes)
        strokes.push_back(s.points);
    geo::Paths open;
    // Tolerancia de unión: los extremos de un contorno bien dibujado coinciden
    // dentro de la resolución del archivo; 10 µm cubre redondeos de formato.
    const geo::Paths loops = geo::joinIntoLoops(strokes, 0.01, &open);
    if (openChains)
        *openChains = static_cast<int>(open.size());
    if (!loops.empty())
        return Clipper2Lib::Union(loops, Clipper2Lib::FillRule::EvenOdd, geo::kClipperPrecision);
    // Contorno dibujado como región rellena (sin trazos)
    if (strokes.empty() && !g.darkArea.empty())
        return g.darkArea;
    return {};
}

std::vector<cam::Hole> placedHoles(const ProjectModel &model)
{
    std::vector<cam::Hole> out;
    const auto T = model.placement().transform();
    const bool identity = model.placement().isIdentity();
    for (int i = 0; i < model.count(); ++i) {
        const auto &l = model.at(i);
        if (!model.isFabricated(i) || !l.source.drill)
            continue;
        if (l.function != LayerFunction::Drill && l.function != LayerFunction::DrillPlated
            && l.function != LayerFunction::DrillNonPlated)
            continue;
        const auto &d = *l.source.drill;
        auto dia = [&](int tool) {
            auto it = d.tools.find(tool);
            return it == d.tools.end() ? 0.0 : it->second.diameter;
        };
        for (const auto &h : d.hits)
            out.push_back({identity ? h.position : T.apply(h.position), dia(h.tool), 0});
        for (const auto &s : d.slotPaths) {
            const double w = dia(s.tool);
            const auto path = identity ? s.path : T.apply(s.path);
            for (size_t k = 0; k + 1 < path.size(); ++k) {
                const double len = std::hypot(path[k + 1].x - path[k].x, path[k + 1].y - path[k].y);
                const int n = std::max(1, static_cast<int>(std::ceil(len / std::max(0.2, w / 2))));
                for (int q = 0; q <= n; ++q)
                    out.push_back({geo::Point(path[k].x + (path[k + 1].x - path[k].x) * q / n,
                                              path[k].y + (path[k + 1].y - path[k].y) * q / n),
                                   w, 0});
            }
        }
    }
    return out;
}

CamInputs buildCamContext(const ProjectModel &model, const machine::MachineProfile &machine,
                          const std::vector<tools::Tool> &library)
{
    CamInputs in;
    auto &c = in.ctx;
    c.board = model.board();
    c.machine = machine;
    c.library = library;
    c.fiducials = model.calibration().fiducials;
    c.arcTolerance = 0.005;
    const auto T = model.placement().transform();
    const bool identity = model.placement().isIdentity();
    auto place = [&](const geo::Paths &p) { return identity ? p : T.apply(p); };

    geo::Paths top, bottom, outline, maskTop, maskBottom;
    for (int i = 0; i < model.count(); ++i) {
        const auto &l = model.at(i);
        const auto &src = l.source;
        if (!model.isFabricated(i))
            continue;
        switch (l.function) {
        case LayerFunction::TopCopper:
        case LayerFunction::BottomCopper: {
            if (!src.gerber)
                break;
            auto &dst = l.function == LayerFunction::TopCopper ? top : bottom;
            const auto placed = place(src.gerber->darkArea);
            dst.insert(dst.end(), placed.begin(), placed.end());
            if (src.gerber->fileAttribute("FilePolarity") == "Negative")
                in.messages.append({Severity::Error, src.name, 0,
                                    QStringLiteral("Capa de cobre de polaridad negativa: no se puede usar para CAM "
                                                   "sin invertirla (no soportado todavía)")});
            break;
        }
        case LayerFunction::TopSolderMask:
        case LayerFunction::BottomSolderMask: {
            // En la capa de máscara, lo dibujado son las aberturas (pads sin máscara)
            if (!src.gerber)
                break;
            auto &dst = l.function == LayerFunction::TopSolderMask ? maskTop : maskBottom;
            const auto placed = place(src.gerber->darkArea);
            dst.insert(dst.end(), placed.begin(), placed.end());
            break;
        }
        case LayerFunction::BoardOutline: {
            if (!src.gerber)
                break;
            int open = 0;
            const auto region = outlineRegionFrom(*src.gerber, &open);
            if (region.empty())
                in.messages.append({Severity::Warning, src.name, 0,
                                    QStringLiteral("El contorno no forma ningún lazo cerrado: no se puede usar para "
                                                   "contornear ni como límite")});
            else if (open > 0)
                in.messages.append({Severity::Warning, src.name, 0,
                                    QStringLiteral("%1 trazo(s) del contorno no cierran y se ignoran").arg(open)});
            const auto placed = place(region);
            outline.insert(outline.end(), placed.begin(), placed.end());
            break;
        }
        case LayerFunction::Drill:
        case LayerFunction::DrillPlated:
        case LayerFunction::DrillNonPlated: {
            if (!src.drill)
                break;
            const auto &d = *src.drill;
            auto plating = [&](int tool) {
                if (l.function == LayerFunction::DrillPlated)
                    return 1;
                if (l.function == LayerFunction::DrillNonPlated)
                    return 2;
                auto it = d.tools.find(tool);
                if (it == d.tools.end())
                    return 0;
                return it->second.plating == excellon::Plating::Plated      ? 1
                     : it->second.plating == excellon::Plating::NonPlated ? 2
                                                                            : 0;
            };
            auto dia = [&](int tool) {
                auto it = d.tools.find(tool);
                return it == d.tools.end() ? 0.0 : it->second.diameter;
            };
            for (const auto &h : d.hits)
                c.holes.push_back({identity ? h.position : T.apply(h.position), dia(h.tool), plating(h.tool)});
            for (const auto &s : d.slotPaths)
                c.slotList.push_back({identity ? s.path : T.apply(s.path), dia(s.tool), plating(s.tool)});
            break;
        }
        default:
            break;
        }
    }
    c.copperTop = geo::unite(top);
    c.copperBottom = geo::unite(bottom);
    c.maskTop = geo::unite(maskTop);
    c.maskBottom = geo::unite(maskBottom);
    if (!outline.empty()) {
        c.outlineRegion = geo::unite(outline);
        c.hasOutline = !c.outlineRegion.empty();
    }
    return in;
}

} // namespace adza::app
