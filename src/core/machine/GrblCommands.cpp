// SPDX-License-Identifier: MIT
#include "GrblCommands.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>

namespace adza::machine::grbl {

namespace {
std::string num(double v)
{
    char b[48];
    std::snprintf(b, sizeof b, "%.4f", v);
    std::string s = b;
    while (!s.empty() && s.back() == '0')
        s.pop_back();
    if (!s.empty() && s.back() == '.')
        s.pop_back();
    if (s == "-0" || s.empty())
        s = "0";
    return s;
}
} // namespace

std::string jog(double dx, double dy, double dz, double feed)
{
    std::string s = "$J=G91 G21";
    if (std::fabs(dx) > 1e-9)
        s += " X" + num(dx);
    if (std::fabs(dy) > 1e-9)
        s += " Y" + num(dy);
    if (std::fabs(dz) > 1e-9)
        s += " Z" + num(dz);
    s += " F" + num(std::max(1.0, feed));
    return s;
}

std::string jogToZ(double z, double feed)
{
    return "$J=G90 G21 Z" + num(z) + " F" + num(std::max(1.0, feed));
}

std::string setXYTo(double x, double y)
{
    return "G10 L20 P1 X" + num(x) + " Y" + num(y);
}

std::string jogToXY(double x, double y, double feed)
{
    return "$J=G90 G21 X" + num(x) + " Y" + num(y) + " F" + num(std::max(1.0, feed));
}

std::string setAxesZero(bool x, bool y, bool z)
{
    std::string s = "G10 L20 P1";
    if (x)
        s += " X0";
    if (y)
        s += " Y0";
    if (z)
        s += " Z0";
    return s;
}

std::string setXYZero()
{
    return "G10 L20 P1 X0 Y0";
}

std::string setZ(double z)
{
    return "G10 L20 P1 Z" + num(z);
}

std::vector<std::string> probeZ(const ProbeConfig &p, double clearance)
{
    const double back = std::max(0.2, p.retract);
    return {
        "G21 G91",
        "G38.2 Z-" + num(p.maxTravel) + " F" + num(p.seekFeed),
        "G0 Z" + num(back),
        "G38.2 Z-" + num(back * 2) + " F" + num(p.latchFeed),
        "G90",
        setZ(p.plateThickness),
        "G0 Z" + num(p.plateThickness + std::max(0.5, clearance)),
    };
}

std::vector<std::string> paperZero(double paperThickness, double clearance)
{
    return {
        "G21 G90",
        setZ(paperThickness),
        "G0 Z" + num(paperThickness + std::max(0.5, clearance)),
    };
}

} // namespace adza::machine::grbl
