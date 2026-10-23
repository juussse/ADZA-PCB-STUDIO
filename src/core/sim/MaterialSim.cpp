// SPDX-License-Identifier: MIT
#include "MaterialSim.h"

#include <algorithm>
#include <cmath>

namespace adza::sim {

namespace {
constexpr double kDeg = 3.14159265358979323846 / 180.0;
constexpr double kDrillHalfAngle = 59.0;   // punta de 118°
}

double toolRadiusAt(const tools::Tool &t, double h)
{
    if (h < 0)
        return 0;
    switch (t.type) {
    case tools::ToolType::VBit: {
        const double r = t.tipDiameter / 2 + h * std::tan(std::clamp(t.angleDeg, 1.0, 179.0) / 2 * kDeg);
        return std::min(r, t.diameter / 2);
    }
    case tools::ToolType::Drill:
        return std::min(t.diameter / 2, h * std::tan(kDrillHalfAngle * kDeg));
    case tools::ToolType::EndMill:
        return t.diameter / 2;
    case tools::ToolType::Laser:
        return t.tipDiameter / 2;
    }
    return 0;
}

double toolHeightForRadius(const tools::Tool &t, double r)
{
    switch (t.type) {
    case tools::ToolType::VBit: {
        if (r <= t.tipDiameter / 2)
            return 0;
        if (r > t.diameter / 2)
            return -1;
        return (r - t.tipDiameter / 2) / std::tan(std::clamp(t.angleDeg, 1.0, 179.0) / 2 * kDeg);
    }
    case tools::ToolType::Drill:
        return r > t.diameter / 2 ? -1 : r / std::tan(kDrillHalfAngle * kDeg);
    case tools::ToolType::EndMill:
        return r > t.diameter / 2 ? -1 : 0;
    case tools::ToolType::Laser:
        return r > t.tipDiameter / 2 ? -1 : 0;
    }
    return -1;
}

void HeightMap::reset(double width, double height, double thickness, double cell, int maxCells)
{
    w_ = std::max(1.0, width);
    h_ = std::max(1.0, height);
    t_ = std::max(0.05, thickness);
    cell_ = cell > 0 ? cell : std::max(0.02, std::sqrt(w_ * h_ / std::max(1000, maxCells)));
    nx_ = std::max(1, static_cast<int>(std::ceil(w_ / cell_)));
    ny_ = std::max(1, static_cast<int>(std::ceil(h_ / cell_)));
    z_.assign(static_cast<size_t>(nx_) * ny_, 0.0f);
    exposed_.assign(static_cast<size_t>(nx_) * ny_, 0);
    newThrough_.clear();
    lastFlat_ = false;
    dirtyMinI_ = 0, dirtyMinJ_ = 0, dirtyMaxI_ = nx_ - 1, dirtyMaxJ_ = ny_ - 1;
}

float HeightMap::heightAt(double x, double y) const
{
    const int i = std::clamp(static_cast<int>(x / cell_), 0, nx_ - 1);
    const int j = std::clamp(static_cast<int>(y / cell_), 0, ny_ - 1);
    return at(i, j);
}

void HeightMap::touch(int i, int j)
{
    dirtyMinI_ = std::min(dirtyMinI_, i);
    dirtyMinJ_ = std::min(dirtyMinJ_, j);
    dirtyMaxI_ = std::max(dirtyMaxI_, i);
    dirtyMaxJ_ = std::max(dirtyMaxJ_, j);
}

void HeightMap::dirtyRect(int &i0, int &j0, int &i1, int &j1) const
{
    i0 = dirtyMinI_, j0 = dirtyMinJ_, i1 = dirtyMaxI_, j1 = dirtyMaxJ_;
}

void HeightMap::clearDirty()
{
    dirtyMinI_ = nx_, dirtyMinJ_ = ny_, dirtyMaxI_ = -1, dirtyMaxJ_ = -1;
}

void HeightMap::markThrough(int i, int j)
{
    if (i < 0 || j < 0 || i >= nx_ || j >= ny_)
        return;
    float &z = z_[static_cast<size_t>(j) * nx_ + i];
    if (z > -static_cast<float>(t_)) {
        z = -static_cast<float>(t_);
        touch(i, j);
    }
}

void HeightMap::cut(const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &tool)
{
    newThrough_.clear();
    // ¿Sigue al tramo anterior, horizontal, a la misma Z y con la misma fresa plana?
    const bool flat = tool.type == tools::ToolType::EndMill && std::fabs(a.z - b.z) < 1e-9;
    const bool follows = flat && lastFlat_ && std::fabs(a.x - lastX_) < 1e-9 && std::fabs(a.y - lastY_) < 1e-9
                         && std::fabs(a.z - lastZ_) < 1e-9 && std::fabs(tool.diameter - lastDia_) < 1e-12;
    lastFlat_ = false;
    if (nx_ == 0)
        return;
    const bool laser = tool.type == tools::ToolType::Laser;
    const double zMin = std::min(a.z, b.z);
    double reach;                       // radio máximo que llega por debajo de la superficie
    if (laser) {
        reach = std::max(tool.tipDiameter, 1e-3) / 2;
    } else {
        if (zMin >= 0)
            return;                     // en el aire
        reach = toolRadiusAt(tool, -zMin);
        if (reach <= 0)
            return;
    }
    const double x0 = std::min(a.x, b.x) - reach, x1 = std::max(a.x, b.x) + reach;
    const double y0 = std::min(a.y, b.y) - reach, y1 = std::max(a.y, b.y) + reach;
    const int i0 = std::max(0, static_cast<int>(std::floor(x0 / cell_))), i1 = std::min(nx_ - 1, static_cast<int>(std::floor(x1 / cell_)));
    const int j0 = std::max(0, static_cast<int>(std::floor(y0 / cell_))), j1 = std::min(ny_ - 1, static_cast<int>(std::floor(y1 / cell_)));
    if (i0 > i1 || j0 > j1)
        return;
    const double dx = b.x - a.x, dy = b.y - a.y, len2 = dx * dx + dy * dy;
    const float bottom = -static_cast<float>(t_);
    const double reach2 = reach * reach;
    const double len = std::sqrt(len2);
    // Celdas dentro del círculo del principio: ya las cortó el tramo anterior (holgura de
    // una milésima de celda para no saltar ninguna que esté justo en el borde)
    const double skip2 = follows ? reach2 - 1e-3 * cell_ * reach : -1;
    for (int j = j0; j <= j1; ++j) {
        const double cy = (j + 0.5) * cell_;
        // Solo el tramo de la fila que toca la cápsula (segmento + radio): en un
        // movimiento diagonal largo el rectángulo envolvente es casi todo vacío.
        double xa = 1e300, xb = -1e300;
        auto circle = [&](double ox, double oy) {
            const double h = cy - oy;
            if (h * h <= reach2) {
                const double w = std::sqrt(reach2 - h * h);
                xa = std::min(xa, ox - w);
                xb = std::max(xb, ox + w);
            }
        };
        circle(a.x, a.y);
        circle(b.x, b.y);
        if (len > 1e-12) {
            // Banda: |(q−a)·n| ≤ r y 0 ≤ (q−a)·u ≤ len, con q = (x, cy)
            const double ux = dx / len, uy = dy / len, nx = -uy, ny = ux;
            double lo = -1e300, hi = 1e300;
            auto clampLinear = [&](double c0, double c1, double vmin, double vmax) {
                // vmin ≤ c0 + c1·x ≤ vmax
                if (std::fabs(c1) < 1e-15) {
                    if (c0 < vmin || c0 > vmax)
                        lo = 1, hi = 0;
                    return;
                }
                double p = (vmin - c0) / c1, q = (vmax - c0) / c1;
                if (p > q)
                    std::swap(p, q);
                lo = std::max(lo, p);
                hi = std::min(hi, q);
            };
            clampLinear(-a.x * nx + (cy - a.y) * ny, nx, -reach, reach);
            clampLinear(-a.x * ux + (cy - a.y) * uy, ux, 0, len);
            if (lo <= hi) {
                xa = std::min(xa, lo);
                xb = std::max(xb, hi);
            }
        }
        if (xa > xb)
            continue;
        const int ia = std::max(i0, static_cast<int>(std::floor(xa / cell_)) - 1);
        const int ib = std::min(i1, static_cast<int>(std::floor(xb / cell_)) + 1);
        // Tramo de la fila dentro del círculo del principio (se salta entero)
        int sa = ib + 1, sb = ib;
        if (skip2 > 0) {
            const double h = cy - a.y;
            if (h * h < skip2) {
                const double ws = std::sqrt(skip2 - h * h);
                sa = static_cast<int>(std::ceil((a.x - ws) / cell_ - 0.5));    // centro ≥ a.x − ws
                sb = static_cast<int>(std::floor((a.x + ws) / cell_ - 0.5));   // centro ≤ a.x + ws
            }
        }
        for (int i = ia; i <= ib; ++i) {
            if (i >= sa && i <= sb) {
                i = sb;   // ya cortado
                continue;
            }
            const double cx = (i + 0.5) * cell_;
            double t = len2 > 1e-18 ? ((cx - a.x) * dx + (cy - a.y) * dy) / len2 : 0.0;
            t = std::clamp(t, 0.0, 1.0);
            const double px = a.x + t * dx, py = a.y + t * dy;
            const double d2 = (cx - px) * (cx - px) + (cy - py) * (cy - py);
            if (d2 > reach2)
                continue;
            const double d = std::sqrt(d2);
            const size_t k = static_cast<size_t>(j) * nx_ + i;
            if (laser) {
                if (!exposed_[k]) {
                    exposed_[k] = 1;
                    touch(i, j);
                }
                continue;
            }
            const double hz = toolHeightForRadius(tool, d);
            if (hz < 0)
                continue;
            // Tramo vertical (taladro, penetración): la punta llega a la Z más baja
            const double ztip = len2 > 1e-12 ? a.z + t * (b.z - a.z) : zMin;
            const float z = std::max(bottom, static_cast<float>(ztip + hz));
            if (z < z_[k]) {
                if (z <= bottom + 1e-4f && z_[k] > bottom + 1e-4f)
                    newThrough_.push_back(static_cast<int>(k));
                z_[k] = z;
                touch(i, j);
            }
        }
    }
    if (flat) {
        lastFlat_ = true;
        lastX_ = b.x, lastY_ = b.y, lastZ_ = b.z, lastDia_ = tool.diameter;
    }
}

} // namespace adza::sim
