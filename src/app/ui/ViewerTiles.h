// SPDX-License-Identifier: MIT
// Dibujo por mosaicos del visor 2D (Preparar, Operaciones).
//
// Las capas y trayectorias se convierten una vez en polígonos en coordenadas del
// mundo (mm), con un índice por zonas. Después la vista se dibuja en mosaicos de
// 256 × 256 píxeles a la escala exacta de la pantalla, en varios hilos, y cada
// mosaico solo recorre la geometría que cae en él. Así:
//   * un relleno grande no obliga a Qt a recorrer todas sus aristas por cada franja
//     de la imagen (lo que hacía tardar 40–75 ms por capa);
//   * al desplazar se reutilizan los mosaicos ya hechos y solo se dibujan los nuevos;
//   * al ampliar, los mosaicos aparecen nítidos en cuanto están, sobre una versión
//     escalada (nunca un hueco vacío).
#pragma once

#include <QColor>
#include <QImage>
#include <QPainterPath>
#include <QPolygonF>
#include <QRect>
#include <QRectF>
#include <QTransform>

#include <memory>
#include <vector>

namespace adza::app {

struct ToolpathGraphics;

namespace tiles {

/// Polígonos (cerrados, para rellenar) o polilíneas, con un índice por zonas.
class Indexed {
public:
    struct Item {
        QPolygonF pts;
        QRectF box;
    };
    void build(std::vector<Item> items);
    /// Índices (sin repetir, en orden) de los elementos cuya caja toca `r`.
    void query(const QRectF &r, std::vector<int> &out) const;
    const std::vector<Item> &items() const { return items_; }
    QRectF bounds() const { return bounds_; }
    bool empty() const { return items_.empty(); }

private:
    std::vector<Item> items_;
    QRectF bounds_;
    int gx_ = 0, gy_ = 0;
    double cw_ = 1, ch_ = 1;
    std::vector<std::vector<int>> cells_;
    std::vector<int> big_;     ///< elementos que cubren media rejilla o más: siempre se consultan
};

/// Caminos de Qt → elementos indexables. `closed` = rellenos; si no, polilíneas troceadas.
Indexed indexPath(const QPainterPath &path, const QTransform &t, bool closed);

struct LayerGeom {
    Indexed fill, lines;
};
std::shared_ptr<const LayerGeom> buildLayer(const QPainterPath &fill, const QPainterPath &hairlines);

struct OpGeom {
    Indexed cuts, drills, conflicts, residual, outOfBounds;
    std::vector<QPointF> drillCenters;
    double toolWidth = 0;
    QPointF firstPoint;
    bool hasFirstPoint = false;
    QRectF bounds;
};
std::shared_ptr<const OpGeom> buildOp(const ToolpathGraphics &g);

/// Lo que se ve: geometría compartida + estilo (color, opacidad, selección).
struct Scene {
    struct Layer {
        std::shared_ptr<const LayerGeom> g;
        QTransform placement;      ///< colocación de la placa (la geometría se guarda sin ella)
        QColor color;
        double opacity = 1;
        bool drill = false;
    };
    struct Op {
        std::shared_ptr<const OpGeom> g;
        QColor color;
        bool selected = false, stale = false;
        int index = 0;
    };
    std::vector<Layer> layers;
    std::vector<Op> ops;
    bool showToolWidth = false;
    QRectF bounds;      ///< todo lo que se dibuja (mm)
    double maxToolWidth = 0;
};

/// Pinta la zona `dev` de la escena (en píxeles del «nivel»: X = espejo·s·x, Y = −s·y)
/// a `s` píxeles por mm. `dpr` escala los grosores fijos en píxeles. Se puede llamar
/// desde cualquier hilo.
QImage renderRegion(const Scene &sc, double s, double mirror, const QRect &dev, double dpr);

/// Zona del mundo (mm) que corresponde a `dev` en el nivel (s, espejo).
QRectF worldRect(const QRect &dev, double s, double mirror);

} // namespace tiles
} // namespace adza::app
