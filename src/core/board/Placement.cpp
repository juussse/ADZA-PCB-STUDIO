// SPDX-License-Identifier: MIT
#include "Placement.h"

namespace adza::board {

geo::Transform2D DesignPlacement::transform() const
{
    const double rad = rotationDeg * geo::kPi / 180.0;
    return geo::Transform2D::translation(offsetX, offsetY) * geo::Transform2D::rotationAbout(rad, pivot);
}

geo::Transform2D machiningTransform(const BoardSetup &b, MachiningSide side)
{
    const auto toWork = geo::Transform2D::translation(-b.stockOrigin.x, -b.stockOrigin.y);
    if (side == MachiningSide::Top)
        return toWork;
    // Espejo respecto a la línea media del material
    const geo::Transform2D mirror =
        b.flipAxis == FlipAxis::AroundY
            ? geo::Transform2D::mirrorAboutVertical(b.stockOrigin.x + b.stockWidth / 2)
            : geo::Transform2D::mirrorAboutHorizontal(b.stockOrigin.y + b.stockHeight / 2);
    return toWork * mirror;
}

} // namespace adza::board
