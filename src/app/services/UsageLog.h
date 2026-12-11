// SPDX-License-Identifier: MIT
// Registro local del uso de la aplicación (monitoreo del flujo de trabajo).
//
// Guarda, en un archivo JSON Lines por sesión, lo que se hace con el programa: páginas
// visitadas y el tiempo en cada una, clics, menús, atajos, ventanas abiertas, valores
// editados, operaciones (importar, guardar, generar…) y los errores y avisos. Nada sale del
// equipo: los archivos quedan en la carpeta de datos del usuario y se pueden exportar como
// un reporte (ZIP con un resumen legible y los registros completos) para analizarlos y
// mejorar la interfaz según el uso real.
//
// Formato de cada línea: {"t":"2026-12-10T16:20:03.123-06:00","ms":1234,"n":7,"tipo":"clic",
// "pag":"Preparar", ...datos}. «ms» = milisegundos desde el inicio de la sesión, «n» = orden.
#pragma once

#include <QDateTime>
#include <QElapsedTimer>
#include <QImage>
#include <QJsonArray>
#include <QFile>
#include <QJsonObject>
#include <QMutex>
#include <QString>
#include <QStringList>

namespace adza::app {

class UsageLog {
public:
    static UsageLog &instance();

    /// Carpeta por omisión: <datos de la aplicación>/registro_uso.
    static QString defaultDirectory();
    /// Activado o no (se recuerda entre sesiones; por omisión, activado).
    static bool savedEnabled();
    static void setSavedEnabled(bool on);

    /// Abre un archivo nuevo de sesión en `dir` (vacío = carpeta por omisión) y escribe el
    /// inicio. Si la sesión anterior no terminó bien, lo anota. Borra las sesiones más
    /// antiguas si hay demasiadas.
    bool start(const QString &dir = QString());
    /// Escribe el fin de sesión (con el tiempo en la página actual) y cierra el archivo.
    void stop();
    bool isActive() const;
    QString directory() const { return dir_; }
    QString currentFile() const;

    /// Anota un evento (no hace nada si no está activo). Seguro desde cualquier hilo.
    void log(const QString &type, const QJsonObject &data = QJsonObject());
    /// Página actual: se añade a cada evento como «pag». Al cambiarla se anota un evento
    /// «pagina» con la anterior y el tiempo que se estuvo en ella.
    void setPage(const QString &page);
    QString page() const;
    /// Número del último evento anotado (para saber qué pasó justo antes de un momento).
    qint64 sequence() const;

    // ----- Reportes de error (botón «Reportar error») -----
    /// Guarda un reporte de error del usuario en <carpeta>/reportes_error.jsonl con la hora en
    /// que se pulsó el botón (`when`), el último evento anotado hasta entonces (`seq`), la
    /// página y la sesión; la captura (si la hay) en <carpeta>/reportes/<id>.png. También lo
    /// anota en la sesión como «reporte_error». Funciona aunque el registro esté desactivado.
    QJsonObject addErrorReport(const QString &description, const QDateTime &when, qint64 seq, const QString &page,
                               const QImage &screenshot = QImage());
    /// Todos los reportes de `dir`, del más antiguo al más reciente.
    static QJsonArray errorReports(const QString &dir);
    /// Los `count` eventos de la sesión del reporte que llevan hasta él (n ≤ el del reporte).
    static QJsonArray eventsBefore(const QString &dir, const QJsonObject &report, int count = 40);

    /// Desvía también los mensajes de Qt (qWarning, qCritical…) al registro como «error_qt».
    void installMessageHandler();

    /// Número máximo de archivos de sesión que se conservan.
    static constexpr int kMaxSessions = 300;

    // ----- Reporte -----
    /// Resumen de las sesiones de `dir` (todas las *.jsonl): Markdown legible.
    static QString summaryMarkdown(const QString &dir);
    /// El mismo resumen en JSON (para analizarlo con herramientas).
    static QJsonObject summaryJson(const QString &dir);
    /// ZIP con resumen.md, resumen.json y sesiones/*.jsonl. Devuelve false si falla.
    static bool exportReport(const QString &dir, const QString &zipPath, QString *error = nullptr);

private:
    UsageLog() = default;
    void writeLine(const QJsonObject &o);
    static void cleanup(const QString &dir);
    static QString previousUnfinished(const QString &dir);

    mutable QMutex mutex_;
    QFile file_;
    QString dir_;
    QString page_;
    QElapsedTimer clock_;
    qint64 pageSince_ = 0;
    qint64 seq_ = 0;
    bool active_ = false;
};

/// Atajo: UsageLog::instance().log(...)
inline void usage(const QString &type, const QJsonObject &data = QJsonObject())
{
    UsageLog::instance().log(type, data);
}

} // namespace adza::app
