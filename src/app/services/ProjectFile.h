// SPDX-License-Identifier: MIT
// Archivo de proyecto .adza: ZIP con project.json y una copia exacta de los
// archivos de fabricación importados (el proyecto no depende de las rutas
// originales). Al abrirlo, las capas se vuelven a interpretar desde esas
// copias, de modo que la geometría siempre procede de los datos de origen.
#pragma once

#include "ProjectModel.h"

#include <QJsonObject>
#include <QString>

namespace adza::app {

struct ProjectLoadResult {
    QList<LayerItem> layers;
    board::BoardSetup board;
    QString machineName;            ///< máquina activa al guardar (informativo)
    QList<ImportMessage> messages;
    bool ok = false;
    QString error;
};

/// Guarda el proyecto. `machineName` se registra como referencia.
bool saveProject(const QString &path, const ProjectModel &model, const QString &machineName, QString *error = nullptr);

/// Abre un proyecto. Es seguro llamarlo fuera del hilo de la interfaz.
ProjectLoadResult loadProject(const QString &path);

QJsonObject boardToJson(const board::BoardSetup &b);
board::BoardSetup boardFromJson(const QJsonObject &o);

} // namespace adza::app
