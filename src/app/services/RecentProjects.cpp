// SPDX-License-Identifier: MIT
#include "RecentProjects.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>

namespace adza::app::recent {

namespace {
const char *kKey = "proyectos/recientes";

QStringList raw()
{
    return QSettings().value(QString::fromLatin1(kKey)).toStringList();
}

void store(const QStringList &l)
{
    QSettings().setValue(QString::fromLatin1(kKey), l);
}

QString norm(const QString &p)
{
    return QDir::cleanPath(QFileInfo(p).absoluteFilePath());
}
} // namespace

QStringList list()
{
    QStringList out;
    for (const QString &p : raw())
        if (QFileInfo::exists(p))
            out << p;
    return out;
}

void add(const QString &path)
{
    if (path.isEmpty())
        return;
    const QString p = norm(path);
    QStringList l = raw();
    l.removeAll(p);
    l.prepend(p);
    while (l.size() > kMax)
        l.removeLast();
    store(l);
}

void remove(const QString &path)
{
    QStringList l = raw();
    l.removeAll(norm(path));
    store(l);
}

void clear()
{
    store({});
}

QString thumbnailPath(const QString &projectPath)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/miniaturas");
    const QByteArray h = QCryptographicHash::hash(norm(projectPath).toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return dir + QLatin1Char('/') + QString::fromLatin1(h) + QStringLiteral(".png");
}

void saveThumbnail(const QString &projectPath, const QImage &img)
{
    if (img.isNull())
        return;
    const QString f = thumbnailPath(projectPath);
    QDir().mkpath(QFileInfo(f).absolutePath());
    img.scaled(QSize(320, 200), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation).save(f, "PNG");
}

QImage thumbnail(const QString &projectPath)
{
    return QImage(thumbnailPath(projectPath));
}

} // namespace adza::app::recent
