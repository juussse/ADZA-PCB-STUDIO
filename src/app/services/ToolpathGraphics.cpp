// SPDX-License-Identifier: MIT
#include "ToolpathGraphics.h"

#include "ImportService.h"

namespace adza::app {

ToolpathGraphics buildGraphics(const cam::OperationResult &r)
{
    ToolpathGraphics g;
    for (const auto &tp : r.toolpaths) {
        if (g.toolWidth == 0)
            g.toolWidth = tp.tool.type == tools::ToolType::Drill ? tp.tool.diameter
                                                                  : tp.tool.effectiveWidthAt(tp.maxDepth());
        for (const auto &c : tp.chains) {
            if (c.pts.size() < 2)
                continue;
            g.cuts.moveTo(c.pts[0].x, c.pts[0].y);
            if (!g.hasFirstPoint) {
                g.firstPoint = QPointF(c.pts[0].x, c.pts[0].y);
                g.hasFirstPoint = true;
            }
            for (size_t i = 1; i < c.pts.size(); ++i)
                g.cuts.lineTo(c.pts[i].x, c.pts[i].y);
            if (c.closed)
                g.cuts.lineTo(c.pts[0].x, c.pts[0].y);
        }
        for (const auto &h : tp.drills) {
            const double rr = tp.tool.diameter / 2;
            g.drills.addEllipse(QPointF(h.pos.x, h.pos.y), rr, rr);
            g.drillCenters.append(QPointF(h.pos.x, h.pos.y));
            if (!g.hasFirstPoint) {
                g.firstPoint = QPointF(h.pos.x, h.pos.y);
                g.hasFirstPoint = true;
            }
        }
    }
    g.conflicts = toPainterPath(r.conflictRegions);
    g.residual = toPainterPath(r.residualRegions);
    g.outOfBounds = toPainterPath(r.outOfBounds);
    return g;
}

} // namespace adza::app
