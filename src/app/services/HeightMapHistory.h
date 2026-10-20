// SPDX-License-Identifier: MIT
// Historial de mapas de alturas: cada mapa medido se guarda en un archivo propio
// (carpeta de datos de la aplicación, «mapas_altura»), para recuperarlo si se
// borra por accidente o se mide otro encima. Se conservan los más recientes.
#pragma once

#include "board/Placement.h"
#include "calib/Calibration.h"

#include <QDateTime>
#include <QList>
#include <QString>

namespace adza::app {

struct HeightMapRecord {
    QString id;                     ///< nombre del archivo (sin extensión)
    QDateTime when;                 ///< cuándo se midió
    QString project;                ///< proyecto (nombre del archivo) o «sin guardar»
    board::MachiningSide side = board::MachiningSide::Top;
    QString probe;
    calib::HeightGrid grid;

    /// Texto corto para el menú: «20/10 10:31 · cara superior · 5 × 4 · placa».
    QString label() const;
};

class HeightMapHistory {
public:
    /// Carpeta del historial (por defecto, la de datos de la aplicación).
    static QString directory();
    /// Para las pruebas: otra carpeta (vacío = la de por defecto).
    static void setDirectory(const QString &dir);
    /// Máximo de mapas que se conservan (los más antiguos se borran).
    static constexpr int kMaxRecords = 40;

    /// Guarda el mapa (si ya hay uno idéntico de la misma cara, no lo repite).
    /// Devuelve el registro guardado (id vacío si falló).
    static HeightMapRecord save(const calib::HeightGrid &grid, board::MachiningSide side, const QString &project,
                                const QString &probe, const QDateTime &when = QDateTime::currentDateTime());
    /// Del más reciente al más antiguo.
    static QList<HeightMapRecord> list();
    static bool load(const QString &id, HeightMapRecord &out);
};

} // namespace adza::app
