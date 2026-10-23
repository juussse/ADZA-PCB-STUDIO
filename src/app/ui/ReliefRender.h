// SPDX-License-Identifier: MIT
// Relieve 3D de la pieza en la simulación: malla del mapa de alturas (con la altura real de
// cada punto, exagerada bajo la superficie como el resto de la vista) rasterizada por
// software en varios hilos, con búfer de profundidad.
//
// * Geometría: una rejilla de como mucho `maxSamples` vértices por lado sobre el mapa; las
//   paredes de los cortes salen de los triángulos entre puntos de distinta altura.
// * Color: el de la textura del material (una celda por píxel), muestreado píxel a píxel con
//   corrección de perspectiva: el detalle fino no depende de la rejilla. En las paredes (el
//   píxel queda por encima del fondo de su celda) el color sale de su altura real: un degradado
//   continuo, sin el ruido de alternar celdas de arriba y de abajo.
// * Luz: por vértice, según la normal de la superficie (luz desde arriba a la izquierda),
//   con diferencias sobre dos pasos de la rejilla para suavizar la escalera de las celdas.
// * Lo atravesado baja hasta el fondo de la pieza y se pinta con el color de la mesa: las
//   paredes de un corte pasante siguen viéndose y no queda un hueco negro.
// * Caras laterales: siguen el perfil del borde (un corte que llega al canto se ve de lado).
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
        QRgb sideColor = qRgb(150, 120, 80);   ///< caras laterales (con su luz)
        QRgb bedColor = qRgb(88, 92, 100);     ///< mesa vista a través de lo atravesado
        QRgb wallTop = qRgb(215, 175, 120);    ///< paredes de los cortes: color junto a la superficie…
        QRgb wallDeep = qRgb(120, 95, 60);     ///< …y en el fondo de la pieza (degradado según la altura)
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
        QRgb flat = 0;                  ///< ≠ 0: color liso ya iluminado (caras laterales)
        float h = 0;                    ///< altura real (mm)
        bool hole = false;              ///< en una celda atravesada
    };
    QImage img_;
    std::vector<float> depth_;
    std::vector<V> verts_;
    std::vector<float> gh_;   ///< altura (exagerada) de cada vértice de la rejilla
    int gx_ = 0, gy_ = 0;
};

} // namespace adza::app
