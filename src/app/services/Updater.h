// SPDX-License-Identifier: MIT
// Actualización del programa desde GitHub Releases (rediseño, ronda 5).
//
// Flujo: se consulta la última versión publicada del repositorio
// (api.github.com/repos/<propietario>/<repo>/releases/latest), se compara con la
// versión instalada, se descarga el ZIP portable de Windows (y su .sha256 si se
// publicó), se descomprime en una carpeta de preparación junto al programa y un
// pequeño script espera a que el programa se cierre, copia los archivos nuevos
// encima y lo vuelve a abrir. Así el usuario no tiene que borrar, descomprimir y
// volver a ejecutar a mano. Los ajustes y proyectos no están en la carpeta del
// programa, así que se conservan.
#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>

#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

namespace adza::app::update {

/// Repositorio por omisión (propietario/nombre); se puede cambiar en el diálogo.
QString defaultRepository();
/// Repositorio configurado (QSettings «actualizaciones/repositorio») o el de omisión.
QString repository();
void setRepository(const QString &ownerSlashName);

/// Compara versiones «0.14.8» / «v0.14.8» por números: <0, 0 o >0.
int compareVersions(const QString &a, const QString &b);

struct Release {
    QString version;      ///< sin la «v» inicial
    QString name;         ///< título de la publicación
    QString notes;        ///< texto de la publicación (Markdown)
    QString assetName;    ///< ZIP elegido
    QUrl assetUrl;
    qint64 assetSize = 0;
    QUrl checksumUrl;     ///< <asset>.sha256, si se publicó
    QUrl pageUrl;         ///< página de la publicación
};

/// Lee la respuesta JSON de «releases/latest». Elige el ZIP portable (prefiere
/// nombres con «portable» o «win»). `error` explica por qué no hay publicación válida.
std::optional<Release> parseRelease(const QByteArray &json, QString &error);

/// Hash SHA-256 que trae un archivo .sha256 («<hex>  nombre» o solo el hex).
QString parseChecksum(const QByteArray &text);

/// Descomprime el ZIP en `stagingDir` (borrándola antes). Si todo va dentro de una
/// sola carpeta (p. ej. «AdzaPCB_portable/»), se quita ese nivel. Rechaza rutas
/// absolutas o con «..». Devuelve la carpeta con el ejecutable, o vacía si falla.
QString extractPackage(const QString &zipPath, const QString &stagingDir, const QString &exeName, QString &error);

/// Script de Windows (.cmd) que espera a que termine el proceso `pid`, copia
/// `stagingDir` sobre `appDir`, borra la preparación y abre `appDir/exeName`.
QString installScript(const QString &stagingDir, const QString &appDir, qint64 pid, const QString &exeName);

/// Consulta y descarga (Qt Network). Sin Qt Network, available() es false.
class Client : public QObject {
    Q_OBJECT
public:
    explicit Client(QObject *parent = nullptr);
    static bool available();
    void checkLatest(const QString &repo);
    /// Descarga `r` a `destFile`; verifica el SHA-256 si la publicación lo trae.
    void download(const Release &r, const QString &destFile);
    void cancel();

signals:
    void checked(const adza::app::update::Release &r);
    void failed(const QString &message);
    void progress(qint64 received, qint64 total);
    void downloaded(const QString &file);

private:
    QNetworkAccessManager *net_ = nullptr;
    QNetworkReply *reply_ = nullptr;
};

} // namespace adza::app::update
