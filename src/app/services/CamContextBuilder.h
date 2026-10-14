// SPDX-License-Identifier: MIT
// Construye las entradas del motor CAM a partir del proyecto, ya en
// coordenadas «colocado» (aplicada la rotación/desplazamiento del diseño).
#pragma once

#include "ProjectModel.h"

namespace adza::app {

struct CamInputs {
    cam::CamContext ctx;
    QList<ImportMessage> messages;   ///< avisos al preparar las entradas
};

CamInputs buildCamContext(const ProjectModel &model, const machine::MachineProfile &machine,
                          const std::vector<tools::Tool> &library);

/// Taladros del diseño (coordenadas «colocado»), sin preparar el resto del
/// contexto (rápido). Las ranuras se dan como agujeros cada medio diámetro.
std::vector<cam::Hole> placedHoles(const ProjectModel &model);

/// Región interior de la placa a partir de una capa de contorno: une los
/// trazos en lazos cerrados (regla par-impar: recortes interiores incluidos).
/// Devuelve vacío si no hay lazos cerrados; `openChains` cuenta los abiertos.
geo::Paths outlineRegionFrom(const gerber::GerberLayer &g, int *openChains = nullptr);

} // namespace adza::app
