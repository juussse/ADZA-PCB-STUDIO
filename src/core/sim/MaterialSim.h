// SPDX-License-Identifier: MIT
// Simulación del arranque de material con un mapa de alturas.
//
// La placa se discretiza en celdas (de ~0,02–0,06 mm según su tamaño). Cada
// celda guarda la altura de la superficie en coordenadas de trabajo
// (0 = superficie del cobre; −espesor = atravesada). Cada movimiento de corte
// rebaja las celdas que barre la herramienta según su forma real:
//   * fresa en V: cono con punta plana (ángulo y diámetro de punta);
//   * fresa recta: cilindro de fondo plano;
//   * broca: punta cónica de 118°;
//   * láser: no rebaja nada; marca la capa protectora como retirada.
// Es una aproximación visual (no modela flexión, desgaste ni rebabas).
#pragma once

#include "../cam/Toolpath.h"
#include "../tools/Tool.h"

#include <cstdint>
#include <vector>

namespace adza::sim {

class HeightMap {
public:
    /// Material de `width` × `height` mm y `thickness` mm de espesor. `cell`
    /// = 0 elige el tamaño de celda automáticamente (≤ `maxCells` celdas).
    void reset(double width, double height, double thickness, double cell = 0, int maxCells = 2'500'000);

    int nx() const { return nx_; }
    int ny() const { return ny_; }
    double cell() const { return cell_; }
    double width() const { return w_; }
    double height() const { return h_; }
    double thickness() const { return t_; }

    float at(int i, int j) const { return z_[static_cast<size_t>(j) * nx_ + i]; }
    /// Alturas fila a fila (j·nx + i), para recorrerlas deprisa.
    const float *data() const { return z_.data(); }
    const uint8_t *exposedData() const { return exposed_.data(); }
    bool exposed(int i, int j) const { return exposed_[static_cast<size_t>(j) * nx_ + i] != 0; }
    bool through(int i, int j) const { return at(i, j) <= -t_ + 1e-4f; }
    /// Altura en la posición (x, y) mm (la de la celda que la contiene).
    float heightAt(double x, double y) const;

    /// Corta un tramo recto de `a` a `b` (coordenadas de trabajo) con la herramienta.
    void cut(const cam::Point3 &a, const cam::Point3 &b, const tools::Tool &tool);
    /// Marca como atravesadas las celdas indicadas (taladros desde la otra cara).
    void markThrough(int i, int j);

    /// Rectángulo de celdas modificadas desde la última llamada a clearDirty().
    bool dirty() const { return dirtyMaxI_ >= dirtyMinI_; }
    void dirtyRect(int &i0, int &j0, int &i1, int &j1) const;
    void clearDirty();
    /// Celdas que se atravesaron en el último cut() (para reflejarlas en la otra cara).
    const std::vector<int> &newlyThrough() const { return newThrough_; }

private:
    void touch(int i, int j);

    int nx_ = 0, ny_ = 0;
    double cell_ = 0.05, w_ = 0, h_ = 0, t_ = 1.6;
    std::vector<float> z_;
    std::vector<uint8_t> exposed_;
    std::vector<int> newThrough_;
    // Último tramo horizontal con fresa plana: el círculo de su final ya está cortado a esa
    // profundidad, así que el tramo siguiente que empieza ahí (misma Z y herramienta) lo salta.
    // En trayectorias de arcos pequeños (cada arco son decenas de tramos de 0,1 mm) evita
    // repasar decenas de veces las mismas celdas.
    bool lastFlat_ = false;
    double lastX_ = 0, lastY_ = 0, lastZ_ = 0, lastDia_ = 0;
    int dirtyMinI_ = 1, dirtyMinJ_ = 1, dirtyMaxI_ = 0, dirtyMaxJ_ = 0;
};

/// Radio de la herramienta a `h` mm por encima de su punta.
double toolRadiusAt(const tools::Tool &t, double h);
/// Altura sobre la punta a la que la herramienta alcanza el radio `r`
/// (negativa si nunca lo alcanza dentro de la parte cortante).
double toolHeightForRadius(const tools::Tool &t, double r);

} // namespace adza::sim
