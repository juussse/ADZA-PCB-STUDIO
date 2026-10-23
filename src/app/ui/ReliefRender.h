// SPDX-License-Identifier: MIT
// Relieve 3D de la pieza en la simulación: malla del mapa de alturas (con la altura real de
// cada punto, exagerada bajo la superficie como el resto de la vista) rasterizada por
// software en varios hilos, con búfer de profundidad.
//
// * Geometría: una rejilla de como mucho `maxSamples` vértices por lado sobre el mapa; las
//   paredes de los cortes salen de los triángulos entre puntos de distinta altura.
// * Color: el de la textura del material (una celda por píxel), muestreado píxel a píxel con
//   corrección de perspectiva: el detalle fino no depende de la rejilla.
// * Luz: por vértice, según la normal de la superficie (luz desde arriba a la izquierda).
// * Lo atravesado no se dibuja (se ve el fondo).
// El búfer de profundidad (1/distancia por píxel) sirve después para que la herramienta
// quede oculta por las paredes y se vea dentro de los huecos.
#pragma once

#include "PcbViewer3D.h"   // OrbitCamera, Vec3

#include "sim/MaterialSim.h"

#include <QImage>

#include <vector>

namespace adza::app {

class ReliefRenderer {
public:
    struct Params {
        const sim::HeightMap *map = nullptr;
        const QImage *colors = nullptr;   ///< una celda por píxel (fila 0 = Y máxima)
        double zScale = 1;                ///< exageración de lo que está bajo la superficie
        int maxSamples = 600;             ///< vértices por lado como mucho
    };

    /// Dibuja el relieve para la cámara y el tamaño de la vista dados.
    void render(const Params &p, const OrbitCamera &cam, int width, int height);
    const QImage &image() const { return img_; }
    /// 1/distancia por píxel (0 = sin relieve), del tamaño de la vista.
    const std::vector<float> &depth() const { return depth_; }
    int gridX() const { return gx_; }
    int gridY() const { return gy_; }

private:
    struct V {
        float sx = 0, sy = 0, iw = 0;   ///< píxel y 1/distancia (iw = 0: no se dibuja)
        float u = 0, v = 0;             ///< celda de la textura
        float light = 1;
    };
    QImage img_;
    std::vector<float> depth_;
    std::vector<V> verts_;
    int gx_ = 0, gy_ = 0;
};

} // namespace adza::app
