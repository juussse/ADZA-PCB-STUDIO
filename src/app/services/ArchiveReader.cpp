// SPDX-License-Identifier: MIT
#include "ArchiveReader.h"

#include <QFile>
#include <QFileInfo>

#include <miniz.h>

namespace adza::app {

QList<SourceFile> readZip(const QString &zipPath, QString &error)
{
    QList<SourceFile> out;
    QFile f(zipPath);
    if (!f.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("No se pudo abrir %1: %2").arg(zipPath, f.errorString());
        return out;
    }
    // Se lee a memoria para no depender de la codificación de rutas de miniz
    // en Windows (rutas con acentos).
    const QByteArray bytes = f.readAll();
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, bytes.constData(), static_cast<size_t>(bytes.size()), 0)) {
        error = QStringLiteral("%1 no es un ZIP válido").arg(QFileInfo(zipPath).fileName());
        return out;
    }
    const mz_uint n = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < n; ++i) {
        mz_zip_archive_file_stat st{};
        if (!mz_zip_reader_file_stat(&zip, i, &st)) {
            error = QStringLiteral("Entrada %1 del ZIP ilegible").arg(i);
            continue; // el lector sigue siendo válido
        }
        if (mz_zip_reader_is_file_a_directory(&zip, i))
            continue;
        size_t size = 0;
        void *data = mz_zip_reader_extract_to_heap(&zip, i, &size, 0);
        if (!data) {
            error = QStringLiteral("No se pudo extraer %1").arg(QString::fromUtf8(st.m_filename));
            continue;
        }
        SourceFile s;
        s.name = QString::fromUtf8(st.m_filename);
        s.origin = zipPath;
        s.data = QByteArray(static_cast<const char *>(data), static_cast<qsizetype>(size));
        mz_free(data);
        out.append(std::move(s));
    }
    mz_zip_reader_end(&zip);
    return out;
}

QList<SourceFile> readInput(const QString &path, QString &error)
{
    if (path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
        return readZip(path, error);
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        error = QStringLiteral("No se pudo abrir %1: %2").arg(path, f.errorString());
        return {};
    }
    SourceFile s;
    s.name = QFileInfo(path).fileName();
    s.origin = path;
    s.data = f.readAll();
    return {s};
}

} // namespace adza::app
