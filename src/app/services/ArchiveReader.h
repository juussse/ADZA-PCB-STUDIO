// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QList>
#include <QString>

namespace adza::app {

/// Contenido de un archivo de entrada (suelto o extraído de un ZIP).
struct SourceFile {
    QString name;        ///< nombre visible (ruta dentro del ZIP o nombre del archivo)
    QString origin;      ///< ruta del archivo en disco (el ZIP si viene de uno)
    QByteArray data;
};

/// Lee todas las entradas de un ZIP (omite carpetas). `error` queda vacío si
/// todo fue bien.
QList<SourceFile> readZip(const QString &zipPath, QString &error);

/// Lee un archivo suelto o, si es .zip, todas sus entradas.
QList<SourceFile> readInput(const QString &path, QString &error);

} // namespace adza::app
