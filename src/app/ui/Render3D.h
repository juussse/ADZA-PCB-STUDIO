// SPDX-License-Identifier: MIT
// Dibujo 3D de la herramienta en la simulación: rasterizador por software con
// búfer de profundidad, solo en el rectángulo que ocupa la herramienta.
//
// * La placa se dibuja aparte (imagen 2D sobre sus caras, con QPainter); aquí
//   solo entra como una caja que escribe profundidad sin color, para que tape
//   la herramienta píxel a píxel.
// * La herramienta es un sólido translúcido minimalista (solo su forma), que
//   se dibuja de atrás hacia delante con prueba de profundidad.
// * Los triángulos se recortan en el plano cercano: la cámara puede estar muy
//   cerca (seguir la herramienta) sin que desaparezca la caja de la placa.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera, Vec3

#include <QImage>
#include <QRect>

#include <cstdint>
#include <vector>

namespace adza::app {

class Render3D {
public:
    struct RV {
        float sx = 0, sy = 0, iw = 0;   ///< píxel (en el recorte) y 1/profundidad
    };

    /// Prepara el fotograma: vista completa de `width`×`height` y recorte `clip`
    /// (solo se dibuja dentro de él; la imagen tiene su tamaño).
    void begin(int width, int height, const OrbitCamera &cam, const QRect &clip);
    /// Proyecta a píxeles del recorte; false si queda detrás de la cámara.
    bool project(const Vec3 &p, RV &out) const;
    QRect clip() const { return clip_; }

    /// Polígono convexo plano (se recorta en el plano cercano).
    void addPolygon(const std::vector<Vec3> &pts, QRgb color, float alpha, bool depthOnly = false);
    /// Caja de la placa: solo profundidad (tapa lo que queda detrás). Sin la cara de arriba
    /// (`top` = false) cuando esa la pone el relieve con setInitialDepth().
    void addOccluderBox(double x0, double y0, double x1, double y1, double zBottom, double zTop, bool top = true);
    /// Profundidad inicial (1/distancia por píxel de la vista completa, `fullWidth` de ancho):
    /// el relieve de la pieza tapa la herramienta y deja verla dentro de los huecos.
    void setInitialDepth(const std::vector<float> &full, int fullWidth);
    /// Sólido de revolución vertical (tronco de cono) translúcido.
    void addFrustum(const Vec3 &base, double h0, double h1, double r0, double r1, QRgb color, float alpha,
                    bool capBottom = true, bool capTop = true);
    void addBox(const Vec3 &c, double hx, double hy, double z0, double z1, QRgb color, float alpha);

    /// Dibuja y devuelve la imagen del recorte (ARGB premultiplicado, fondo transparente).
    const QImage &finish();

    size_t triangleCount() const { return tris_.size(); }
    /// Profundidad (1/distancia) en un píxel del recorte; 0 = vacío.
    float depthAt(int x, int y) const
    {
        if (x < 0 || y < 0 || x >= w_ || y >= h_)
            return 0;
        return depth_[static_cast<size_t>(y) * w_ + x];
    }

private:
    struct Tri {
        RV v[3];
        bool depthOnly = false;
        QRgb color = 0xffffffff;   ///< ya sombreado
        float alpha = 1;
        float depth = 0;           ///< para ordenar los translúcidos
    };
    void raster(const Tri &t);

    int fullW_ = 0, fullH_ = 0, w_ = 0, h_ = 0;
    QRect clip_;
    Vec3 pos_, r_, u_, f_;
    double focal_ = 1;
    QImage img_;
    std::vector<float> depth_;
    std::vector<Tri> tris_;
};

} // namespace adza::app
