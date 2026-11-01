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
    board::DesignPlacement placement;
    QList<cam::OperationSpec> operations;
    SequenceSettings sequence;
    calib::ProjectCalibration calibration;
    board::WorkMode mode = board::WorkMode::Pcb;   ///< proyectos anteriores a la v0.10: PCB
    board::WorkMaterial material;
    QList<GcodeSource> gcode;       ///< programas G-code del modo estándar
    gcode::JobTransform jobTransform;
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
QJsonObject placementToJson(const board::DesignPlacement &p);
board::DesignPlacement placementFromJson(const QJsonObject &o);
QJsonObject operationToJson(const cam::OperationSpec &s);
cam::OperationSpec operationFromJson(const QJsonObject &o, QString *error = nullptr);
QJsonObject materialToJson(const board::WorkMaterial &m);
QJsonObject jobTransformToJson(const gcode::JobTransform &t);
/// Proyectos de antes de la v0.11.12 (una colocación común): la da a cada programa que no tenga
/// la suya, con el «centro de lo que corta» como el del conjunto (como se colocaban).
void applyLegacyTransform(QList<GcodeSource> &gcode, const gcode::JobTransform &common);
gcode::JobTransform jobTransformFromJson(const QJsonObject &o);
board::WorkMaterial materialFromJson(const QJsonObject &o);
QJsonObject calibrationToJson(const calib::ProjectCalibration &c);
calib::ProjectCalibration calibrationFromJson(const QJsonObject &o, const board::BoardSetup &b);

} // namespace adza::app
