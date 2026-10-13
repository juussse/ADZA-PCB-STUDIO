// SPDX-License-Identifier: MIT
// Adza PCB Studio — primitivas geométricas 2D.
//
// Convenciones del núcleo:
//   * Unidades: milímetros.
//   * Ejes: X hacia la derecha, Y hacia ARRIBA (igual que Gerber y que la CNC).
//     La inversión de Y para la pantalla es exclusiva de la capa de vista.
//   * Las operaciones booleanas y de desplazamiento usan Clipper2 en aritmética
//     entera. Clipper2 2.x escala por potencias de dos: con 6 decimales la
//     rejilla es 2^-20 mm (≈ 0.95 nm), muy por debajo de cualquier tolerancia
//     de fabricación.
#pragma once

#include <clipper2/clipper.h>

#include <vector>

namespace adza::geo {

using Point = Clipper2Lib::PointD;
using Path  = Clipper2Lib::PathD;
using Paths = Clipper2Lib::PathsD;

/// Decimales pedidos a Clipper2 (resolución efectiva 2^-20 mm ≈ 1 nm).
constexpr int kClipperPrecision = 6;

/// Error de cuerda máximo por defecto al aproximar arcos y círculos (mm).
constexpr double kDefaultArcTolerance = 0.002;

constexpr double kPi = 3.14159265358979323846;

struct BBox {
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool valid = false;

    void extend(const Point &p);
    void extend(const BBox &o);
    double width() const { return valid ? maxX - minX : 0.0; }
    double height() const { return valid ? maxY - minY : 0.0; }
};

BBox bounds(const Path &path);
BBox bounds(const Paths &paths);

/// Área con signo sumada (polígonos exteriores positivos, agujeros negativos
/// si la orientación es la estándar de Clipper2). Para un resultado de una
/// operación booleana es el área neta cubierta.
double area(const Paths &paths);

// --- Operaciones booleanas (regla de relleno NonZero) ----------------------
Paths unite(const Paths &subjects);
Paths unite(const Paths &a, const Paths &b);
/// Unión de muchos objetos independientes (cada uno bien orientado). Usa un
/// orden espacial (curva de Morton): une bloques de vecinos y después los
/// resultados en una sola pasada. Con decenas de miles de objetos es varias
/// veces más rápida que una única unión de todo.
Paths uniteMany(std::vector<Paths> items);
Paths subtract(const Paths &subjects, const Paths &clips);
Paths intersect(const Paths &subjects, const Paths &clips);

/// Engrosa polilíneas abiertas con extremos y uniones redondos (trazo de una
/// herramienta o apertura circular de radio `radius`).
Paths inflateOpenRound(const Paths &lines, double radius,
                       double arcTolerance = kDefaultArcTolerance);

/// Desplaza contornos cerrados (delta > 0 crece, < 0 reduce) con uniones
/// redondas.
Paths offsetRound(const Paths &closed, double delta,
                  double arcTolerance = kDefaultArcTolerance);

// --- Formas básicas --------------------------------------------------------
/// Número de segmentos necesarios para aproximar un arco de radio `r` y
/// barrido `sweepRad` con error de cuerda <= tol. Mínimo 1 (arcos) / 8 (círculos
/// completos los pide quien llama).
int arcSegments(double r, double sweepRad, double tol = kDefaultArcTolerance);

/// Puntos de un arco, incluidos los extremos. `sweepRad` positivo = antihorario.
Path arcPoints(const Point &center, double r, double startRad, double sweepRad,
               double tol = kDefaultArcTolerance);

Path circle(const Point &center, double radius, double tol = kDefaultArcTolerance);
Path rectangle(const Point &center, double width, double height);
/// Rectángulo con extremos semicirculares sobre el lado mayor.
Path obround(const Point &center, double width, double height,
             double tol = kDefaultArcTolerance);
/// Envolvente de un círculo de radio `r` desplazado de `a` a `b` ("estadio"):
/// el área barrida por una herramienta o apertura circular en un segmento.
/// La unión de los estadios de una polilínea equivale a engrosarla con
/// uniones y extremos redondos.
Path stadium(const Point &a, const Point &b, double r, double tol = kDefaultArcTolerance);
/// Polígono regular inscrito en un círculo de diámetro `outerDiameter`;
/// el primer vértice está en el ángulo `rotationDeg`.
Path regularPolygon(const Point &center, double outerDiameter, int vertices,
                    double rotationDeg);

/// Separa un conjunto de polígonos en islas: cada isla es un contorno
/// exterior con sus agujeros (y lo que haya dentro de ellos queda como otra isla).
std::vector<Paths> splitIslands(const Paths &region);

/// Recorta polilíneas ABIERTAS contra una región cerrada (intersección).
/// Para recortar un contorno cerrado como trazo, repita su primer punto al final.
Paths clipOpen(const Paths &lines, const Paths &region);

/// Une polilíneas cuyos extremos coinciden (tolerancia `tol`) en lazos
/// cerrados. Devuelve los lazos cerrados; las cadenas que no cierran se
/// devuelven en `open`.
Paths joinIntoLoops(const Paths &polylines, double tol, Paths *open = nullptr);

/// Longitud de una polilínea (abierta).
double length(const Path &p);

/// Envolvente convexa (Andrew monotone chain), orientación antihoraria.
Path convexHull(std::vector<Point> pts);

// --- Transformación afín 2D -------------------------------------------------
/// x' = a·x + b·y + tx ;  y' = c·x + d·y + ty
class Transform2D {
public:
    double a = 1, b = 0, c = 0, d = 1, tx = 0, ty = 0;

    static Transform2D identity() { return {}; }
    static Transform2D translation(double dx, double dy);
    static Transform2D rotation(double radians);            // alrededor del origen
    static Transform2D rotationAbout(double radians, const Point &pivot);
    static Transform2D scaling(double s);
    static Transform2D scaling(double sx, double sy);
    /// Reflexión respecto a la recta vertical x = x0  (x → 2·x0 − x).
    static Transform2D mirrorAboutVertical(double x0);
    /// Reflexión respecto a la recta horizontal y = y0  (y → 2·y0 − y).
    static Transform2D mirrorAboutHorizontal(double y0);

    /// Composición: (this * o)(p) = this(o(p)) — primero `o`, después `this`.
    Transform2D operator*(const Transform2D &o) const;

    Point apply(const Point &p) const;
    Path apply(const Path &p) const;
    Paths apply(const Paths &p) const;

    double determinant() const { return a * d - b * c; }
    /// Verdadero si la transformación invierte la orientación (reflexión).
    bool isReflection() const { return determinant() < 0; }
    bool isIdentity(double eps = 1e-12) const;
    Transform2D inverse() const;
};

/// Invierte la orientación de cada contorno (necesario tras una reflexión
/// para conservar la convención exterior/agujero).
Paths reversed(const Paths &paths);

} // namespace adza::geo
