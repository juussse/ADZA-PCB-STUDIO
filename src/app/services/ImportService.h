// SPDX-License-Identifier: MIT
// Importación de archivos de fabricación: lectura, detección del formato,
// interpretación (núcleo), clasificación de la capa y preparación de la
// geometría para dibujar. Es seguro ejecutarlo fuera del hilo de la interfaz.
#pragma once

#include "excellon/DrillLayer.h"
#include "gerber/GerberLayer.h"
#include "layers/LayerClassifier.h"
#include "ArchiveReader.h"

#include <QList>
#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <QStringList>

#include <atomic>
#include <memory>

namespace adza::app {

enum class SourceFormat { Gerber, Excellon };

/// Mensaje de importación listo para mostrar.
struct ImportMessage {
    Severity severity = Severity::Info;
    QString file;
    int line = 0;
    QString text;
};

struct ImportedLayer {
    QString name;                       ///< nombre del archivo (o entrada del ZIP)
    QString origin;                     ///< ruta en disco
    QByteArray raw;                     ///< contenido original (se guarda en el proyecto)
    SourceFormat format = SourceFormat::Gerber;
    layers::Classification detected;    ///< clasificación automática

    std::shared_ptr<const gerber::GerberLayer> gerber;     ///< si format == Gerber
    std::shared_ptr<const excellon::DrillLayer> drill;     ///< si format == Excellon

    /// Geometría preparada para dibujar (mm, Y hacia arriba; la vista invierte Y).
    QPainterPath fill;                  ///< áreas oscuras / taladros
    QPainterPath hairlines;             ///< trazos de ancho cero (p. ej. contornos)
    QRectF bounds;
    /// Caja de las líneas centrales de los trazos (sin su ancho). Para un
    /// contorno de placa, el borde real es la línea central.
    QRectF centerlineBounds;

    int warningCount = 0;
    int errorCount = 0;
};

struct ImportResult {
    QList<ImportedLayer> layers;
    QList<ImportMessage> messages;      ///< incluye los diagnósticos de cada capa
    bool cancelled = false;
};

/// Importa una lista de rutas (archivos sueltos o ZIP). `cancel` permite
/// abortar entre archivos.
ImportResult importFiles(const QStringList &paths, const std::atomic_bool *cancel = nullptr);

/// Avisos de capas exportadas en espejo respecto al contorno (reflejadas en X = 0).
QList<ImportMessage> mirroredLayerMessages(const QList<ImportedLayer> &layers);

/// Interpreta contenidos ya leídos (p. ej. desde un archivo de proyecto).
ImportResult importSources(const QList<SourceFile> &files, const std::atomic_bool *cancel = nullptr);

/// Convierte polígonos del núcleo en un QPainterPath (regla de relleno de
/// enrollamiento: los agujeros tienen orientación opuesta).
QPainterPath toPainterPath(const geo::Paths &paths);

} // namespace adza::app
