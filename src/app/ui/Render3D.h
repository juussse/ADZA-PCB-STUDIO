// SPDX-License-Identifier: MIT
// Dibujo 3D de verdad para la simulación: rasterizador por software con búfer
// de profundidad (z-buffer), corrección de perspectiva y varios hilos.
//
// * La placa es una malla 3D generada del mapa de alturas de cada cara: las
//   ranuras, los taladros y el contorno tienen profundidad real (con la
//   exageración de Z elegida) y paredes. El detalle fino (0,05 mm) se
//   conserva por píxel: el color sale de la textura y la luz de las normales
//   del mapa de alturas a resolución completa.
// * Nivel de detalle por mosaicos según la distancia a la cámara, y se
//   descartan los que quedan fuera de la vista.
// * La herramienta es una malla translúcida que se dibuja después de lo opaco,
//   con prueba de profundidad: la placa la tapa píxel a píxel.
// * Las trayectorias son líneas 3D con prueba de profundidad.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera, Vec3
#include "sim/MaterialSim.h"

#include <QImage>

#include <array>
#include <cstdint>
#include <vector>

namespace adza::app {

/// Datos de la placa que necesita el sombreado.
struct BoardShade {
    const sim::HeightMap *map[2] = {nullptr, nullptr};   ///< 0 = cara de arriba (la que se mecaniza), 1 = la de abajo
    const QImage *tex[2] = {nullptr, nullptr};           ///< colores por celda (fila 0 = Y máxima)
    double width = 100, height = 70, thickness = 1.6, copper = 0.035;
    double zScale = 10;
    bool copperTop = true, copperBottom = true;
    bool mirrorX = true;    ///< la cara de abajo se ve en espejo en X (volteo alrededor de Y); si no, en Y
};

class Render3D {
public:
    struct RV {
        float sx = 0, sy = 0, iw = 0;   ///< pantalla y 1/profundidad
        float wx = 0, wy = 0, wz = 0;   ///< posición en el mundo (ya multiplicada por iw)
    };
    enum Kind : uint8_t { Surface, Wall, Solid };
    struct Tri {
        RV v[3];
        Kind kind = Solid;
        uint8_t side = 0;               ///< Surface: mapa 0 o 1
        float nx = 0, ny = 0, nz = 1;   ///< normal plana (Wall, Solid)
        QRgb color = 0xffffffff;        ///< Solid
        float alpha = 1;                ///< Solid translúcido < 1
        float depth = 0;                ///< para ordenar los translúcidos
    };

    /// Prepara el fotograma (tamaño en píxeles lógicos).
    void begin(int width, int height, const OrbitCamera &cam, QRgb background);
    bool project(const Vec3 &p, RV &out) const;
    /// Píxeles por mm a la distancia `dist` de la cámara.
    double pixelsPerMm(double dist) const { return focal_ / std::max(dist, 1e-6); }
    Vec3 cameraPos() const { return pos_; }

    void addTri(const RV &a, const RV &b, const RV &c, Kind k, uint8_t side = 0, Vec3 n = {0, 0, 1},
                QRgb color = 0xffffffff, float alpha = 1);
    /// Añade la malla de la placa (las dos caras, las paredes y los cantos).
    void addBoard(const BoardShade &b, const std::array<std::vector<std::vector<float>>, 2> &mips);
    /// Añade un sólido de revolución vertical (tronco de cono) translúcido.
    void addFrustum(const Vec3 &base, double h0, double h1, double r0, double r1, QRgb color, float alpha, bool caps = true);
    void addBox(const Vec3 &c, double hx, double hy, double z0, double z1, QRgb color, float alpha);
    /// Línea 3D con prueba de profundidad.
    void addLine(const Vec3 &a, const Vec3 &b, QRgb color, float alpha, bool dashed = false);

    /// Dibuja todo y devuelve la imagen.
    const QImage &finish(const BoardShade &b);

    size_t triangleCount() const { return opaque_.size() + translucent_.size(); }
    /// Profundidad en un píxel (0 = vacío); para pruebas.
    float depthAt(int x, int y) const { return depth_[static_cast<size_t>(y) * w_ + x]; }

private:
    void rasterBand(int y0, int y1, const BoardShade &b, bool translucentPass);
    QRgb shade(const Tri &t, float wx, float wy, float wz, const BoardShade &b) const;

    int w_ = 0, h_ = 0;
    Vec3 pos_, r_, u_, f_;
    double focal_ = 1;
    QRgb bg_ = 0xff1c2026;
    QImage img_;
    std::vector<float> depth_;
    std::vector<Tri> opaque_, translucent_;
    struct Line {
        RV a, b;
        QRgb color;
        float alpha;
        bool dashed;
    };
    std::vector<Line> lines_;
};

/// Pirámide de mínimos de un mapa de alturas (nivel 0 = el propio mapa).
void buildMinMips(const sim::HeightMap &m, std::vector<std::vector<float>> &mips, int levels = 6);
/// Actualiza la pirámide en el rectángulo de celdas [i0,i1]×[j0,j1].
void updateMinMips(const sim::HeightMap &m, std::vector<std::vector<float>> &mips, int i0, int j0, int i1, int j1);

} // namespace adza::app
