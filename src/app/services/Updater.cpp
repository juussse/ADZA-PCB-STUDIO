// SPDX-License-Identifier: MIT
#include "Updater.h"
#include "ArchiveReader.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>

#ifdef ADZA_HAVE_NETWORK
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#endif

namespace adza::app::update {

QString defaultRepository()
{
    return QStringLiteral("juussse/ADZA-PCB-STUDIO");   // repositorio público donde se publican las versiones
}

QString repository()
{
    const QString r = QSettings().value(QStringLiteral("actualizaciones/repositorio")).toString().trimmed();
    // El nombre antiguo (nunca existió en GitHub) se cambia por el repositorio real
    if (r.isEmpty() || r.compare(QLatin1String("juussse/Adza_pcb_studio"), Qt::CaseInsensitive) == 0)
        return defaultRepository();
    return r;
}

void setRepository(const QString &ownerSlashName)
{
    const QString r = ownerSlashName.trimmed();
    if (r.isEmpty() || r == defaultRepository())
        QSettings().remove(QStringLiteral("actualizaciones/repositorio"));
    else
        QSettings().setValue(QStringLiteral("actualizaciones/repositorio"), r);
}

int compareVersions(const QString &a, const QString &b)
{
    auto parts = [](QString v) {
        v = v.trimmed();
        if (v.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
            v.remove(0, 1);
        QList<int> out;
        static const QRegularExpression lead(QStringLiteral("^(\\d+)"));
        for (const QString &p : v.split(QLatin1Char('.'))) {
            const auto m = lead.match(p);
            out << (m.hasMatch() ? m.captured(1).toInt() : 0);
        }
        return out;
    };
    const QList<int> x = parts(a), y = parts(b);
    for (int i = 0; i < std::max(x.size(), y.size()); ++i) {
        const int p = i < x.size() ? x[i] : 0, q = i < y.size() ? y[i] : 0;
        if (p != q)
            return p < q ? -1 : 1;
    }
    return 0;
}

std::optional<Release> parseRelease(const QByteArray &json, QString &error)
{
    error.clear();
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(json, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject()) {
        error = QStringLiteral("La respuesta de GitHub no es válida");
        return std::nullopt;
    }
    const QJsonObject o = doc.object();
    Release r;
    r.version = o.value(QStringLiteral("tag_name")).toString();
    if (r.version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
        r.version.remove(0, 1);
    r.name = o.value(QStringLiteral("name")).toString();
    r.notes = o.value(QStringLiteral("body")).toString();
    r.pageUrl = QUrl(o.value(QStringLiteral("html_url")).toString());
    if (r.version.isEmpty()) {
        error = QStringLiteral("La publicación no tiene versión (etiqueta)");
        return std::nullopt;
    }
    // ZIP portable: primero el que diga «portable» o «win»; si no, cualquier ZIP
    QJsonObject best;
    int bestScore = -1;
    const QJsonArray assets = o.value(QStringLiteral("assets")).toArray();
    for (const auto &v : assets) {
        const QJsonObject a = v.toObject();
        const QString n = a.value(QStringLiteral("name")).toString().toLower();
        if (!n.endsWith(QLatin1String(".zip")))
            continue;
        const int score = (n.contains(QLatin1String("portable")) ? 2 : 0) + (n.contains(QLatin1String("win")) ? 1 : 0);
        if (score > bestScore) {
            bestScore = score;
            best = a;
        }
    }
    if (bestScore < 0) {
        error = QStringLiteral("La versión %1 no trae el paquete .zip para instalar").arg(r.version);
        return std::nullopt;
    }
    r.assetName = best.value(QStringLiteral("name")).toString();
    r.assetUrl = QUrl(best.value(QStringLiteral("browser_download_url")).toString());
    r.assetSize = static_cast<qint64>(best.value(QStringLiteral("size")).toDouble());
    for (const auto &v : assets) {
        const QJsonObject a = v.toObject();
        if (a.value(QStringLiteral("name")).toString().compare(r.assetName + QStringLiteral(".sha256"), Qt::CaseInsensitive) == 0)
            r.checksumUrl = QUrl(a.value(QStringLiteral("browser_download_url")).toString());
    }
    return r;
}

QString parseChecksum(const QByteArray &text)
{
    const auto m = QRegularExpression(QStringLiteral("\\b([0-9a-fA-F]{64})\\b")).match(QString::fromLatin1(text));
    return m.hasMatch() ? m.captured(1).toLower() : QString();
}

QString extractPackage(const QString &zipPath, const QString &stagingDir, const QString &exeName, QString &error)
{
    error.clear();
    QList<SourceFile> files = readZip(zipPath, error);
    if (!error.isEmpty())
        return {};
    if (files.isEmpty()) {
        error = QStringLiteral("El paquete está vacío");
        return {};
    }
    // Rutas seguras y relativas
    for (const auto &f : files) {
        const QString n = QDir::fromNativeSeparators(f.name);
        if (n.startsWith(QLatin1Char('/')) || n.contains(QLatin1String("../")) || n == QLatin1String("..")
            || (n.size() > 1 && n[1] == QLatin1Char(':'))) {
            error = QStringLiteral("El paquete tiene una ruta no permitida: %1").arg(f.name);
            return {};
        }
    }
    // ¿Todo dentro de una sola carpeta? Se quita ese nivel
    QString prefix;
    {
        const QString first = QDir::fromNativeSeparators(files.first().name);
        const int slash = first.indexOf(QLatin1Char('/'));
        if (slash > 0) {
            prefix = first.left(slash + 1);
            for (const auto &f : files)
                if (!QDir::fromNativeSeparators(f.name).startsWith(prefix)) {
                    prefix.clear();
                    break;
                }
        }
    }
    QDir staging(stagingDir);
    if (staging.exists() && !staging.removeRecursively()) {
        error = QStringLiteral("No se pudo vaciar la carpeta de preparación %1").arg(stagingDir);
        return {};
    }
    QDir().mkpath(stagingDir);
    bool hasExe = false;
    for (const auto &f : files) {
        const QString rel = QDir::fromNativeSeparators(f.name).mid(prefix.size());
        if (rel.isEmpty())
            continue;
        const QString dest = staging.filePath(rel);
        QDir().mkpath(QFileInfo(dest).absolutePath());
        QFile out(dest);
        if (!out.open(QIODevice::WriteOnly) || out.write(f.data) != f.data.size()) {
            error = QStringLiteral("No se pudo escribir %1").arg(dest);
            return {};
        }
        hasExe = hasExe || rel.compare(exeName, Qt::CaseInsensitive) == 0;
    }
    if (!hasExe) {
        error = QStringLiteral("El paquete no contiene %1").arg(exeName);
        return {};
    }
    return staging.absolutePath();
}

QString installScript(const QString &stagingDir, const QString &appDir, qint64 pid, const QString &exeName)
{
    const QString s = QDir::toNativeSeparators(stagingDir), a = QDir::toNativeSeparators(appDir);
    QString t;
    t += QStringLiteral("@echo off\r\n");
    t += QStringLiteral("rem Actualizacion de Adza PCB Studio: espera a que se cierre, copia y vuelve a abrir\r\n");
    t += QStringLiteral("chcp 65001 >nul\r\n");
    t += QStringLiteral(":espera\r\n");
    t += QStringLiteral("tasklist /FI \"PID eq %1\" 2>nul | find \"%1\" >nul && (timeout /t 1 /nobreak >nul & goto espera)\r\n").arg(pid);
    t += QStringLiteral("robocopy \"%1\" \"%2\" /E /R:10 /W:1 /NFL /NDL /NJH /NJS >nul\r\n").arg(s, a);
    t += QStringLiteral("if %errorlevel% GEQ 8 (\r\n");
    t += QStringLiteral("  echo No se pudieron copiar los archivos nuevos. La version anterior sigue instalada.\r\n");
    t += QStringLiteral("  pause\r\n");
    t += QStringLiteral("  exit /b 1\r\n");
    t += QStringLiteral(")\r\n");
    t += QStringLiteral("rmdir /S /Q \"%1\"\r\n").arg(s);
    t += QStringLiteral("start \"\" \"%1\\%2\"\r\n").arg(a, exeName);
    t += QStringLiteral("(goto) 2>nul & del \"%~f0\"\r\n");
    return t;
}

// ---------------------------------------------------------------------------
Client::Client(QObject *parent) : QObject(parent)
{
#ifdef ADZA_HAVE_NETWORK
    net_ = new QNetworkAccessManager(this);
#endif
}

bool Client::available()
{
#ifdef ADZA_HAVE_NETWORK
    return true;
#else
    return false;
#endif
}

void Client::cancel()
{
#ifdef ADZA_HAVE_NETWORK
    if (reply_) {
        reply_->abort();
        reply_ = nullptr;
    }
#endif
}

#ifdef ADZA_HAVE_NETWORK
namespace {
QNetworkRequest request(const QUrl &url)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("AdzaPCBStudio-Actualizador"));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    return req;
}

QString networkError(QNetworkReply *r)
{
    const int code = r->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code == 404)
        return QStringLiteral("No se encontró ninguna versión publicada en el repositorio");
    if (code == 403)
        return QStringLiteral("GitHub limitó las consultas por ahora; inténtelo más tarde");
    return QStringLiteral("Sin conexión con GitHub: %1").arg(r->errorString());
}
} // namespace
#endif

void Client::checkLatest(const QString &repo)
{
#ifdef ADZA_HAVE_NETWORK
    cancel();
    const QUrl url(QStringLiteral("https://api.github.com/repos/%1/releases/latest").arg(repo.trimmed()));
    reply_ = net_->get(request(url));
    QNetworkReply *r = reply_;
    connect(r, &QNetworkReply::finished, this, [this, r] {
        r->deleteLater();
        if (reply_ == r)
            reply_ = nullptr;
        if (r->error() == QNetworkReply::OperationCanceledError)
            return;
        if (r->error() != QNetworkReply::NoError) {
            emit failed(networkError(r));
            return;
        }
        QString err;
        const auto rel = parseRelease(r->readAll(), err);
        if (!rel) {
            emit failed(err);
            return;
        }
        emit checked(*rel);
    });
#else
    Q_UNUSED(repo);
    emit failed(QStringLiteral("Esta compilación no incluye Qt Network"));
#endif
}

void Client::download(const Release &rel, const QString &destFile)
{
#ifdef ADZA_HAVE_NETWORK
    cancel();
    auto fetchZip = [this, rel, destFile](const QString &expected) {
        reply_ = net_->get(request(rel.assetUrl));
        QNetworkReply *r = reply_;
        connect(r, &QNetworkReply::downloadProgress, this, &Client::progress);
        connect(r, &QNetworkReply::finished, this, [this, r, destFile, expected] {
            r->deleteLater();
            if (reply_ == r)
                reply_ = nullptr;
            if (r->error() == QNetworkReply::OperationCanceledError)
                return;
            if (r->error() != QNetworkReply::NoError) {
                emit failed(networkError(r));
                return;
            }
            const QByteArray data = r->readAll();
            if (!expected.isEmpty()
                && QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex()) != expected) {
                emit failed(QStringLiteral("El paquete descargado no coincide con su .sha256: no se instala"));
                return;
            }
            QFile f(destFile);
            if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size()) {
                emit failed(QStringLiteral("No se pudo guardar la descarga en %1").arg(destFile));
                return;
            }
            f.close();
            emit downloaded(destFile);
        });
    };
    if (!rel.checksumUrl.isValid()) {
        fetchZip(QString());
        return;
    }
    reply_ = net_->get(request(rel.checksumUrl));
    QNetworkReply *r = reply_;
    connect(r, &QNetworkReply::finished, this, [this, r, fetchZip] {
        r->deleteLater();
        if (reply_ == r)
            reply_ = nullptr;
        if (r->error() == QNetworkReply::OperationCanceledError)
            return;
        if (r->error() != QNetworkReply::NoError) {
            emit failed(networkError(r));
            return;
        }
        fetchZip(parseChecksum(r->readAll()));
    });
#else
    Q_UNUSED(rel);
    Q_UNUSED(destFile);
    emit failed(QStringLiteral("Esta compilación no incluye Qt Network"));
#endif
}

} // namespace adza::app::update
