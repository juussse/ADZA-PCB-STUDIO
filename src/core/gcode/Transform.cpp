// SPDX-License-Identifier: MIT
#include "Transform.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace adza::gcode {

namespace {
constexpr double kPi = 3.14159265358979323846;

struct Word {
    char letter;
    std::string raw;    ///< tal cual (letra y número)
    double value;
};

/// Palabras y comentarios de una línea; false si la línea no se entiende (se deja igual).
bool splitLine(const std::string &raw, std::vector<Word> &words, std::string &comments)
{
    std::string code;
    for (size_t i = 0; i < raw.size(); ++i) {
        const char ch = raw[i];
        if (ch == '(') {
            const size_t e = raw.find(')', i);
            if (e == std::string::npos)
                return false;
            comments += raw.substr(i, e - i + 1);
            i = e;
            continue;
        }
        if (ch == ';') {
            comments += raw.substr(i);
            break;
        }
        if (!std::isspace(static_cast<unsigned char>(ch)))
            code.push_back(ch);
    }
    for (size_t i = 0; i < code.size();) {
        if (!std::isalpha(static_cast<unsigned char>(code[i])))
            return false;
        size_t j = i + 1;
        while (j < code.size() && (std::isdigit(static_cast<unsigned char>(code[j])) || code[j] == '.' || code[j] == '-' || code[j] == '+'))
            ++j;
        const std::string num = code.substr(i + 1, j - i - 1);
        char *end = nullptr;
        const double v = std::strtod(num.c_str(), &end);
        if (num.empty() || end != num.c_str() + num.size())
            return false;
        words.push_back({static_cast<char>(std::toupper(static_cast<unsigned char>(code[i]))), code.substr(i, j - i), v});
        i = j;
    }
    return true;
}

int gKey(double v)
{
    return static_cast<int>(std::lround(v * 10));
}
} // namespace

bool JobTransform::identity() const
{
    return std::fabs(dx) < 1e-12 && std::fabs(dy) < 1e-12 && std::fabs(std::remainder(rotationDeg, 360.0)) < 1e-12
        && std::fabs(scale - 1) < 1e-12 && !mirrorX && !mirrorY;
}

bool JobTransform::operator==(const JobTransform &o) const
{
    return dx == o.dx && dy == o.dy && rotationDeg == o.rotationDeg && scale == o.scale && mirrorX == o.mirrorX
        && mirrorY == o.mirrorY && pivot == o.pivot;
}

void Affine2D::apply(double x, double y, double &ox, double &oy) const
{
    ox = a * x + b * y + e;
    oy = c * x + d * y + f;
}

void Affine2D::applyVector(double x, double y, double &ox, double &oy) const
{
    ox = a * x + b * y;
    oy = c * x + d * y;
}

Affine2D makeAffine(const JobTransform &t, double px, double py)
{
    const double th = t.rotationDeg * kPi / 180.0;
    double cs = std::cos(th), sn = std::sin(th);
    // Giros exactos de 90°: sin restos como 6e-17 en el G-code
    if (std::fabs(cs) < 1e-12)
        cs = 0;
    if (std::fabs(sn) < 1e-12)
        sn = 0;
    const double s = t.scale, mx = t.mirrorX ? -1.0 : 1.0, my = t.mirrorY ? -1.0 : 1.0;
    Affine2D m;
    m.a = s * cs * mx;
    m.b = -s * sn * my;
    m.c = s * sn * mx;
    m.d = s * cs * my;
    m.e = px + t.dx - (m.a * px + m.b * py);
    m.f = py + t.dy - (m.c * px + m.d * py);
    return m;
}

TransformResult transformProgram(const std::string &text, const Affine2D &t)
{
    TransformResult r;
    r.text.reserve(text.size() + text.size() / 8);
    const bool mixes = std::fabs(t.b) > 1e-12 || std::fabs(t.c) > 1e-12;   // X' depende de Y (o al revés)
    const bool flip = t.det() < 0;                                         // espejo: G2 ↔ G3
    const bool linearIdentity = std::fabs(t.a - 1) < 1e-12 && std::fabs(t.d - 1) < 1e-12 && !mixes;
    const double rScale = std::sqrt(std::fabs(t.det()));
    bool absolute = true;
    double unit = 1.0;      // mm por unidad del programa
    int motion = -1, plane = 17;
    int outMotion = -1;     // modo de movimiento vigente en el texto que se escribe
    double px = 0, py = 0, pz = 0;   // posición en curso (mm, coordenadas originales)
    bool knownX = false, knownY = false, knownZ = false;
    bool warnedSpecial = false, warnedLinear = false, errUnknown = false;

    int line = 0;
    size_t start = 0;
    while (start < text.size()) {
        size_t end = text.find('\n', start);
        const bool hasNl = end != std::string::npos;
        if (!hasNl)
            end = text.size();
        std::string raw = text.substr(start, end - start);
        start = hasNl ? end + 1 : end;
        ++line;
        const bool cr = !raw.empty() && raw.back() == '\r';
        if (cr)
            raw.pop_back();

        std::vector<Word> words;
        std::string comments;
        std::string out = raw;
        if (splitLine(raw, words, comments) && !words.empty()) {
            int motionHere = -1;
            bool special = false;
            bool hasX = false, hasY = false, hasZ = false, hasI = false, hasJ = false, hasK = false, hasR = false;
            double X = 0, Y = 0, Z = 0, I = 0, J = 0, K = 0, R = 0;
            // Primero los G (unidades y modos valen para toda la línea), después las coordenadas
            for (const auto &w : words) {
                if (w.letter != 'G')
                    continue;
                const int g = gKey(w.value);
                if (g == 0 || g == 10 || g == 20 || g == 30 || (g >= 382 && g <= 385))
                    motionHere = g >= 382 ? 1 : g / 10;   // la sonda se mueve en recto, como G1
                else if (g == 800)
                    motion = -1;
                else if (g == 170 || g == 180 || g == 190)
                    plane = g / 10;
                else if (g == 200)
                    unit = 25.4;
                else if (g == 210)
                    unit = 1.0;
                else if (g == 900)
                    absolute = true;
                else if (g == 910)
                    absolute = false;
                else if (g == 530 || g == 280 || g == 300 || g == 100 || g == 920)
                    special = true;
            }
            for (const auto &w : words) {
                switch (w.letter) {
                case 'X': hasX = true, X = w.value * unit; break;
                case 'Y': hasY = true, Y = w.value * unit; break;
                case 'Z': hasZ = true, Z = w.value * unit; break;
                case 'I': hasI = true, I = w.value * unit; break;
                case 'J': hasJ = true, J = w.value * unit; break;
                case 'K': hasK = true, K = w.value * unit; break;
                case 'R': hasR = true, R = w.value * unit; break;
                default: break;
                }
            }
            if (motionHere >= 0)
                motion = motionHere;
            const int m = motionHere >= 0 ? motionHere : motion;
            const bool isArc = m == 2 || m == 3;
            // Posición original antes y después de la línea (para los arcos que se pasan a rectas)
            const double fx = px, fy = py, fz = pz;
            auto advance = [&] {
                if (absolute) {
                    if (hasX)
                        px = X, knownX = true;
                    if (hasY)
                        py = Y, knownY = true;
                    if (hasZ)
                        pz = Z, knownZ = true;
                } else {
                    px += hasX ? X : 0;
                    py += hasY ? Y : 0;
                    pz += hasZ ? Z : 0;
                }
            };
            const int dec = unit > 1 ? 5 : 4;
            auto num = [&](double mmValue) { return formatNumber(mmValue / unit, dec); };

            if (special) {
                // Se deja tal cual: la posición en curso deja de conocerse
                if (!warnedSpecial) {
                    r.diagnostics.push_back({Severity::Warning, line,
                                             "G53/G28/G30/G10/G92 no se transforman: revise esa parte del programa en la simulación"});
                    warnedSpecial = true;
                }
                if (hasX || hasY || hasZ)
                    knownX = knownY = knownZ = false;
                if (motionHere >= 0)
                    outMotion = motionHere;
            } else if (isArc && plane != 17 && !linearIdentity && (hasX || hasY || hasZ || hasI || hasJ || hasK || hasR)) {
                // Arco en el plano XZ o YZ girado, espejado o escalado: ya no es un arco en un plano
                // de GRBL. Se escribe como tramos rectos (G1) con la tolerancia de GRBL ($12).
                advance();
                if (!knownX || !knownY || !knownZ) {
                    if (!errUnknown)
                        r.diagnostics.push_back({Severity::Error, line,
                                                 "Para pasar a rectas un arco en XZ/YZ hace falta conocer antes X, Y y Z"});
                    errUnknown = true;
                }
                if (!warnedLinear) {
                    r.diagnostics.push_back({Severity::Info, line,
                                             "Los arcos en los planos XZ/YZ (G18/G19) se escriben como tramos rectos al girar, "
                                             "espejar o escalar: mismo recorrido (desviación ≤ 0,002 mm)"});
                    warnedLinear = true;
                }
                const double offA = plane == 18 ? K : J;   // G18: (Z, X) → K I; G19: (Y, Z) → J K
                const double offB = plane == 18 ? I : K;
                std::vector<cam::Point3> pts;
                arcPoints({fx, fy, fz}, {px, py, pz}, plane, m == 2, hasR, R, offA, offB, 0.002, pts);
                // El resto de palabras de la línea (avance, husillo…) van en el primer tramo
                std::string extra;
                for (const auto &w : words)
                    if (std::string("GXYZIJKR").find(w.letter) == std::string::npos)
                        extra += " " + w.raw;
                double lx = 0, ly = 0, lz = fz;
                t.apply(fx, fy, lx, ly);
                std::string lines;
                for (size_t i = 0; i < pts.size(); ++i) {
                    double ox, oy;
                    t.apply(pts[i].x, pts[i].y, ox, oy);
                    std::string l = "G1";
                    if (absolute)
                        l += " X" + num(ox) + " Y" + num(oy) + " Z" + num(pts[i].z);
                    else
                        l += " X" + num(ox - lx) + " Y" + num(oy - ly) + " Z" + num(pts[i].z - lz);
                    lx = ox, ly = oy, lz = pts[i].z;
                    if (i == 0) {
                        l += extra;
                        if (!comments.empty())
                            l += " " + comments;
                    }
                    if (i > 0)
                        lines += cr ? "\r\n" : "\n";
                    lines += l;
                }
                out = lines;
                outMotion = 1;
            } else if (hasX || hasY || ((hasI || hasJ || hasR) && isArc)) {
                // Destino transformado
                double ox = 0, oy = 0;
                bool writeX = hasX, writeY = hasY;
                if (absolute) {
                    double tx = hasX ? X : px, ty = hasY ? Y : py;
                    if (mixes && (hasX || hasY)) {
                        if ((!hasX && !knownX) || (!hasY && !knownY)) {
                            if (!errUnknown)
                                r.diagnostics.push_back(
                                    {Severity::Error, line,
                                     "Para girar hace falta conocer X e Y, y esta línea solo trae una sin que antes se haya dado la otra"});
                            errUnknown = true;
                        }
                        writeX = writeY = true;
                    }
                    t.apply(tx, ty, ox, oy);
                } else {
                    t.applyVector(hasX ? X : 0, hasY ? Y : 0, ox, oy);
                    if (mixes && (hasX || hasY))
                        writeX = writeY = true;
                }
                advance();
                double oi = 0, oj = 0;
                bool writeI = hasI, writeJ = hasJ;
                if (isArc && (hasI || hasJ)) {
                    t.applyVector(I, J, oi, oj);
                    if (mixes)
                        writeI = writeJ = true;
                }
                std::string code;
                bool doneXY = false, doneIJ = false, doneG = false;
                auto put = [&code](const std::string &w) {
                    if (!code.empty())
                        code += ' ';
                    code += w;
                };
                // Modo de movimiento que escribe esta línea: el original, con el sentido invertido
                // si hay espejo. Si no coincide con el vigente en el texto (por un espejo o por
                // tramos rectos anteriores), se escribe explícito.
                const int outM = flip && isArc ? (m == 2 ? 3 : 2) : m;
                const bool explicitArc = isArc && (flip || motionHere < 0);
                if (motionHere < 0 && m >= 0 && outM != outMotion)
                    put("G" + std::to_string(outM));
                for (const auto &w : words) {
                    if (w.letter == 'G' && explicitArc && !doneG) {
                        const int g = gKey(w.value);
                        if (g == 20 || g == 30) {
                            put("G" + std::to_string(outM));
                            doneG = true;
                            continue;
                        }
                    }
                    if (w.letter == 'X' || w.letter == 'Y') {
                        if (!doneXY) {
                            if (writeX)
                                put("X" + num(ox));
                            if (writeY)
                                put("Y" + num(oy));
                            doneXY = true;
                        }
                        continue;
                    }
                    if ((w.letter == 'I' || w.letter == 'J') && isArc && plane == 17) {
                        if (!doneIJ) {
                            if (writeI)
                                put("I" + num(oi));
                            if (writeJ)
                                put("J" + num(oj));
                            doneIJ = true;
                        }
                        continue;
                    }
                    if (w.letter == 'R' && isArc) {
                        put("R" + num(R * rScale));
                        continue;
                    }
                    put(w.raw);
                }
                if (m >= 0)
                    outMotion = outM;
                out = code + (comments.empty() ? std::string() : " " + comments);
            } else {
                // Sin X/Y: solo puede cambiar Z (y el modo); el texto queda igual
                advance();
                if (motionHere >= 0)
                    outMotion = motionHere;   // la palabra se copia tal cual
            }
        }
        // Correspondencia de líneas (un arco pasado a rectas ocupa varias)
        const int produced = 1 + static_cast<int>(std::count(out.begin(), out.end(), '\n'));
        for (int k = 0; k < produced; ++k)
            r.lineMap.push_back(line);
        r.text += out;
        if (cr)
            r.text += '\r';
        if (hasNl)
            r.text += '\n';
    }
    return r;
}

bool feedBounds(const Program &p, double &minX, double &minY, double &maxX, double &maxY)
{
    bool any = false;
    for (const auto &m : p.moves) {
        if (m.kind != MoveKind::Feed)
            continue;
        for (const auto &q : {m.from, m.to}) {
            if (!any) {
                minX = maxX = q.x;
                minY = maxY = q.y;
                any = true;
            }
            minX = std::min(minX, q.x), maxX = std::max(maxX, q.x);
            minY = std::min(minY, q.y), maxY = std::max(maxY, q.y);
        }
    }
    return any;
}

} // namespace adza::gcode
