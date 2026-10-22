// SPDX-License-Identifier: MIT
// Trayectorias de herramienta.
//
// Coordenadas: XY en el sistema «colocado» (el del visor, vista superior);
// Z de trabajo: 0 = superficie del cobre de la cara que se mecaniza,
// negativo = dentro del material. La transformación a la cara mecanizada y
// el registro con la placa real se aplican al exportar el G-code (Etapa E).
#pragma once

#include "../geometry/Geometry.h"
#include "../tools/Tool.h"

#include <vector>

namespace adza::cam {

struct Point3 {
    double x = 0, y = 0, z = 0;
};

/// Cadena de corte continua (la herramienta no se levanta dentro de ella).
struct CutChain {
    std::vector<Point3> pts;
    bool closed = false;
    /// > 0: lazo recorrido en varios niveles de profundidad (cada nivel = los vértices del lazo
    /// más uno que lo cierra). Se puede empezar por cualquier punto del contorno.
    int loopLevels = 0;
};

struct DrillHole {
    geo::Point pos;
    double depth = 0;   ///< profundidad positiva
};

/// Trayectoria con una única herramienta.
struct Toolpath {
    tools::Tool tool;
    std::string label;              ///< p. ej. "Broca 0.8 mm (24 agujeros)"
    std::vector<CutChain> chains;
    std::vector<DrillHole> drills;
    int repeat = 1;                 ///< láser: repeticiones completas

    bool empty() const { return chains.empty() && drills.empty(); }
    /// Profundidad máxima (positiva) alcanzada.
    double maxDepth() const;
    geo::BBox bounds() const;
};

struct ToolpathStats {
    double cutLength = 0;           ///< mm de corte (o de exposición láser)
    double rapidLength = 0;         ///< mm de desplazamientos rápidos (estimados)
    int plunges = 0;
    int drillCount = 0;
    double estimatedSeconds = 0;    ///< estimación sin aceleraciones (orientativa)
};

/// Ancho barrido por la herramienta a la profundidad dada (radio = ancho/2).
double sweptRadius(const tools::Tool &t, double depth);

/// Área barrida por una trayectoria (para validar la envolvente).
geo::Paths sweptArea(const Toolpath &tp, double arcTolerance = 0.01);

/// Estadísticas y tiempo estimado. `safeZ` (mm sobre la superficie) y
/// `rapidFeed` (mm/min) proceden del perfil de máquina.
ToolpathStats computeStats(const Toolpath &tp, double safeZ, double rapidFeed);

/// Ordena las cadenas para reducir los desplazamientos (vecino más cercano con
/// distancias exactas; en lazos elige el punto del contorno más próximo como entrada).
void orderChains(std::vector<CutChain> &chains, geo::Point start);

/// Enlace de tramos sin subir la herramienta.
struct LinkParams {
    double travelZ = 5;             ///< altura de desplazamiento (mm)
    double plungeClearance = 0.5;   ///< bajada rápida hasta esta altura
    double rapidXY = 2000, rapidZ = 500;   ///< mm/min
    double accelXY = 200, accelZ = 100;    ///< mm/s² (cada tramo de subir y bajar arranca y frena)
    /// Se sigue abajo aunque tarde hasta este factor más que subir y bajar: cada penetración
    /// castiga a las fresas finas y deja marca, así que a igualdad (o casi) se prefiere no subir.
    double preferDown = 1.25;
    /// Si el camino recto toca algo que debe quedar, buscar un rodeo por el material retirado.
    bool route = true;
    double arcTolerance = 0.01;
};
/// Une cadenas consecutivas cuando hay un camino entre el final de una y el
/// principio de la siguiente, recorrido a la profundidad de corte, que queda dentro
/// del material que la propia trayectoria retira (a esa profundidad o más) y es
/// más rápido que subir, desplazarse y bajar (con `preferDown` de margen). Primero
/// se prueba la línea recta; si toca algo que debe quedar, un rodeo por lo retirado
/// (búsqueda en una rejilla local y suavizado comprobado con la geometría exacta).
/// Así no se toca nada que deba quedar (cobre, pestañas). Devuelve cuántos enlaces se hicieron.
int linkChains(Toolpath &tp, const LinkParams &p);

/// Camino de `a` a `b` para el centro de una herramienta de radio `r` sin que esta salga de
/// `allowed`, de longitud ≤ `maxLen`. Devuelve la polilínea (con `a` y `b`) o vacía si no hay.
std::vector<geo::Point> routeInside(const geo::Point &a, const geo::Point &b, const geo::Paths &allowed, double r,
                                    double maxLen, double tol);
void orderDrills(std::vector<DrillHole> &holes, geo::Point start);

} // namespace adza::cam
