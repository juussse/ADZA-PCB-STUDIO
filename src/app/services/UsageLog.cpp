// SPDX-License-Identifier: MIT
#include "UsageLog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMap>
#include <QMutexLocker>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTextStream>

#include <miniz.h>

#include <algorithm>

namespace adza::app {

namespace {

const char *kEnabledKey = "registroUso/activo";
QtMessageHandler g_previousHandler = nullptr;
thread_local bool g_inHandler = false;

void messageHandler(QtMsgType type, const QMessageLogContext &ctx, const QString &msg)
{
    if (!g_inHandler && type != QtDebugMsg && type != QtInfoMsg) {
        g_inHandler = true;
        static const char *levels[] = {"debug", "aviso", "critico", "fatal", "info"};
        QJsonObject o{{QStringLiteral("nivel"), QString::fromLatin1(levels[std::clamp(int(type), 0, 4)])},
                      {QStringLiteral("texto"), msg.left(400)}};
        if (ctx.category && qstrcmp(ctx.category, "default") != 0)
            o.insert(QStringLiteral("categoria"), QString::fromLatin1(ctx.category));
        UsageLog::instance().log(QStringLiteral("error_qt"), o);
        g_inHandler = false;
    }
    if (g_previousHandler)
        g_previousHandler(type, ctx, msg);
}

QString isoNow()
{
    const QDateTime now = QDateTime::currentDateTime();
    return now.toOffsetFromUtc(now.offsetFromUtc()).toString(Qt::ISODateWithMs);
}

QStringList sessionFiles(const QString &dir)
{
    QDir d(dir);
    QStringList files = d.entryList({QStringLiteral("sesion_*.jsonl")}, QDir::Files, QDir::Name);
    for (QString &f : files)
        f = d.filePath(f);
    return files;
}

QList<QJsonObject> readEvents(const QString &path)
{
    QList<QJsonObject> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    while (!f.atEnd()) {
        const QByteArray line = f.readLine().trimmed();
        if (line.isEmpty())
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(line);
        if (doc.isObject())
            out << doc.object();
    }
    return out;
}

/// Nombre con el que se agrupa una acción: el texto visible, o el nombre interno, o la ayuda.
QString actionLabel(const QJsonObject &e)
{
    for (const char *k : {"texto", "obj", "tip", "teclas", "clase"}) {
        const QString v = e.value(QLatin1String(k)).toString().trimmed();
        if (!v.isEmpty())
            return v;
    }
    return QStringLiteral("?");
}

bool isAction(const QString &type)
{
    static const QStringList kinds = {QStringLiteral("clic"),     QStringLiteral("menu"),
                                      QStringLiteral("atajo"),    QStringLiteral("eleccion"),
                                      QStringLiteral("edicion"),  QStringLiteral("pestana_interna"),
                                      QStringLiteral("operacion")};
    return kinds.contains(type);
}

QString actionKey(const QJsonObject &e)
{
    const QString type = e.value(QStringLiteral("tipo")).toString();
    QString label = type == QLatin1String("operacion") ? e.value(QStringLiteral("nombre")).toString() : actionLabel(e);
    const QString ctrl = e.value(QStringLiteral("control")).toString();
    if (!ctrl.isEmpty() && (type == QLatin1String("eleccion") || type == QLatin1String("edicion")))
        label = ctrl + QStringLiteral(" = ") + label;
    return QStringLiteral("%1 · %2 [%3]").arg(type, label, e.value(QStringLiteral("pag")).toString());
}

QString fmtDuration(qint64 ms)
{
    const qint64 s = ms / 1000;
    if (s < 60)
        return QStringLiteral("%1 s").arg(s);
    if (s < 3600)
        return QStringLiteral("%1 min %2 s").arg(s / 60).arg(s % 60);
    return QStringLiteral("%1 h %2 min").arg(s / 3600).arg((s % 3600) / 60);
}

template <class Map> QList<QPair<QString, qint64>> sortedDesc(const Map &m, int limit)
{
    QList<QPair<QString, qint64>> v;
    for (auto it = m.cbegin(); it != m.cend(); ++it)
        v.append({it.key(), static_cast<qint64>(it.value())});
    std::stable_sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second > b.second; });
    if (limit > 0 && v.size() > limit)
        v.resize(limit);
    return v;
}

QJsonArray toJsonArray(const QList<QPair<QString, qint64>> &v, const char *name, const char *value)
{
    QJsonArray a;
    for (const auto &p : v)
        a.append(QJsonObject{{QLatin1String(name), p.first}, {QLatin1String(value), p.second}});
    return a;
}

} // namespace

// ---------------------------------------------------------------------------
UsageLog &UsageLog::instance()
{
    static UsageLog log;
    return log;
}

QString UsageLog::defaultDirectory()
{
    QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (base.isEmpty())
        base = QDir::homePath() + QStringLiteral("/.adza");
    return base + QStringLiteral("/registro_uso");
}

bool UsageLog::savedEnabled()
{
    return QSettings().value(QLatin1String(kEnabledKey), true).toBool();
}

void UsageLog::setSavedEnabled(bool on)
{
    QSettings().setValue(QLatin1String(kEnabledKey), on);
}

QString UsageLog::previousUnfinished(const QString &dir)
{
    const QStringList files = sessionFiles(dir);
    if (files.isEmpty())
        return {};
    QFile f(files.last());
    if (!f.open(QIODevice::ReadOnly))
        return {};
    // Basta la última línea
    const qint64 size = f.size();
    f.seek(std::max<qint64>(0, size - 4096));
    const QList<QByteArray> lines = f.readAll().trimmed().split('\n');
    if (lines.isEmpty())
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(lines.last().trimmed());
    if (doc.isObject() && doc.object().value(QStringLiteral("tipo")).toString() == QLatin1String("fin_sesion"))
        return {};
    return QFileInfo(files.last()).fileName();
}

void UsageLog::cleanup(const QString &dir)
{
    QStringList files = sessionFiles(dir);
    while (files.size() > kMaxSessions)
        QFile::remove(files.takeFirst());
}

bool UsageLog::start(const QString &dirIn)
{
    stop();
    const QString dir = dirIn.isEmpty() ? defaultDirectory() : dirIn;
    if (!QDir().mkpath(dir))
        return false;
    const QString unfinished = previousUnfinished(dir);
    cleanup(dir);
    {
        QMutexLocker lock(&mutex_);
        dir_ = dir;
        QString name = QStringLiteral("sesion_%1.jsonl").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")));
        // Dos sesiones en el mismo segundo (pruebas): sufijo
        for (int i = 2; QFile::exists(QDir(dir).filePath(name)); ++i)
            name = QStringLiteral("sesion_%1_%2.jsonl")
                       .arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss")))
                       .arg(i);
        file_.setFileName(QDir(dir).filePath(name));
        if (!file_.open(QIODevice::WriteOnly | QIODevice::Append | QIODevice::Text))
            return false;
        clock_.start();
        pageSince_ = 0;
        seq_ = 0;
        active_ = true;
    }
    log(QStringLiteral("inicio_sesion"),
        {{QStringLiteral("version"), QCoreApplication::applicationVersion()},
         {QStringLiteral("so"), QSysInfo::prettyProductName()},
         {QStringLiteral("qt"), QString::fromLatin1(qVersion())}});
    if (!unfinished.isEmpty())
        log(QStringLiteral("sesion_anterior_interrumpida"), {{QStringLiteral("archivo"), unfinished}});
    return true;
}

void UsageLog::stop()
{
    if (!isActive())
        return;
    qint64 pageMs = 0;
    {
        QMutexLocker lock(&mutex_);
        pageMs = clock_.elapsed() - pageSince_;
    }
    log(QStringLiteral("fin_sesion"), {{QStringLiteral("duracion_ms"), clock_.elapsed()}, {QStringLiteral("pag_ms"), pageMs}});
    QMutexLocker lock(&mutex_);
    active_ = false;
    file_.close();
}

bool UsageLog::isActive() const
{
    QMutexLocker lock(&mutex_);
    return active_;
}

QString UsageLog::currentFile() const
{
    QMutexLocker lock(&mutex_);
    return active_ ? file_.fileName() : QString();
}

QString UsageLog::page() const
{
    QMutexLocker lock(&mutex_);
    return page_;
}

void UsageLog::setPage(const QString &page)
{
    QString prev;
    qint64 spent = 0;
    {
        QMutexLocker lock(&mutex_);
        if (page == page_)
            return;
        prev = page_;
        const qint64 now = active_ ? clock_.elapsed() : 0;
        spent = now - pageSince_;
        pageSince_ = now;
        page_ = page;
    }
    log(QStringLiteral("pagina"), {{QStringLiteral("de"), prev}, {QStringLiteral("a"), page}, {QStringLiteral("previa_ms"), spent}});
}

void UsageLog::log(const QString &type, const QJsonObject &data)
{
    QMutexLocker lock(&mutex_);
    if (!active_)
        return;
    QJsonObject o;
    o.insert(QStringLiteral("t"), isoNow());
    o.insert(QStringLiteral("ms"), clock_.elapsed());
    o.insert(QStringLiteral("n"), ++seq_);
    o.insert(QStringLiteral("tipo"), type);
    if (!page_.isEmpty())
        o.insert(QStringLiteral("pag"), page_);
    for (auto it = data.begin(); it != data.end(); ++it)
        o.insert(it.key(), it.value());
    writeLine(o);
}

void UsageLog::writeLine(const QJsonObject &o)
{
    file_.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    file_.write("\n");
    file_.flush(); // si el programa se cierra de golpe, lo anotado no se pierde
}

void UsageLog::installMessageHandler()
{
    static bool installed = false;
    if (installed)
        return;
    installed = true;
    g_previousHandler = qInstallMessageHandler(messageHandler);
}

// ---------------------------------------------------------------------------
// Reporte
QJsonObject UsageLog::summaryJson(const QString &dir)
{
    const QStringList files = sessionFiles(dir);
    QHash<QString, qint64> pageMs, actions, shortcuts, transitions, bigrams, problems, windows;
    QHash<QString, qint64> windowMs;
    QMap<QString, qint64> perDay;
    qint64 totalMs = 0, events = 0, interrupted = 0, idleS = 0;
    QJsonArray sessions;
    QStringList versions;
    for (const QString &path : files) {
        const QList<QJsonObject> ev = readEvents(path);
        if (ev.isEmpty())
            continue;
        events += ev.size();
        qint64 lastMs = 0;
        QString lastAction, version, start;
        bool ended = false;
        int actionCount = 0;
        for (const QJsonObject &e : ev) {
            const QString type = e.value(QStringLiteral("tipo")).toString();
            lastMs = std::max<qint64>(lastMs, e.value(QStringLiteral("ms")).toInteger());
            if (type == QLatin1String("inicio_sesion")) {
                version = e.value(QStringLiteral("version")).toString();
                start = e.value(QStringLiteral("t")).toString();
            } else if (type == QLatin1String("fin_sesion")) {
                ended = true;
                const QString p = e.value(QStringLiteral("pag")).toString();
                if (!p.isEmpty())
                    pageMs[p] += e.value(QStringLiteral("pag_ms")).toInteger();
            } else if (type == QLatin1String("pagina")) {
                const QString from = e.value(QStringLiteral("de")).toString();
                const QString to = e.value(QStringLiteral("a")).toString();
                if (!from.isEmpty()) {
                    pageMs[from] += e.value(QStringLiteral("previa_ms")).toInteger();
                    transitions[from + QStringLiteral(" → ") + to]++;
                }
            } else if (type == QLatin1String("atajo")) {
                shortcuts[e.value(QStringLiteral("teclas")).toString() + QStringLiteral("  ") +
                          e.value(QStringLiteral("texto")).toString()]++;
            } else if (type == QLatin1String("ventana_abre")) {
                windows[e.value(QStringLiteral("titulo")).toString()]++;
            } else if (type == QLatin1String("ventana_cierra")) {
                windowMs[e.value(QStringLiteral("titulo")).toString()] += e.value(QStringLiteral("duracion_ms")).toInteger();
            } else if (type == QLatin1String("error") || type == QLatin1String("aviso") ||
                       type == QLatin1String("error_qt")) {
                QString txt = e.value(QStringLiteral("titulo")).toString();
                const QString body = e.value(QStringLiteral("texto")).toString().section(QLatin1Char('\n'), 0, 0);
                txt = txt.isEmpty() ? body : txt + QStringLiteral(": ") + body;
                problems[QStringLiteral("%1 · %2").arg(type, txt.left(160))]++;
            } else if (type == QLatin1String("inactivo")) {
                idleS += e.value(QStringLiteral("segundos")).toInteger();
            }
            if (isAction(type)) {
                const QString key = actionKey(e);
                actions[key]++;
                ++actionCount;
                if (!lastAction.isEmpty())
                    bigrams[lastAction + QStringLiteral("  ⟶  ") + key]++;
                lastAction = key;
            }
        }
        if (!ended)
            ++interrupted;
        totalMs += lastMs;
        if (!version.isEmpty() && !versions.contains(version))
            versions << version;
        perDay[start.left(10)] += lastMs;
        sessions.append(QJsonObject{{QStringLiteral("archivo"), QFileInfo(path).fileName()},
                                    {QStringLiteral("inicio"), start},
                                    {QStringLiteral("version"), version},
                                    {QStringLiteral("duracion_ms"), lastMs},
                                    {QStringLiteral("eventos"), static_cast<qint64>(ev.size())},
                                    {QStringLiteral("acciones"), actionCount},
                                    {QStringLiteral("cerrada_bien"), ended}});
    }
    QJsonArray winArr;
    for (const auto &p : sortedDesc(windows, 40))
        winArr.append(QJsonObject{{QStringLiteral("titulo"), p.first},
                                  {QStringLiteral("veces"), p.second},
                                  {QStringLiteral("promedio_ms"), p.second ? windowMs.value(p.first) / p.second : 0}});
    QJsonObject days;
    for (auto it = perDay.cbegin(); it != perDay.cend(); ++it)
        days.insert(it.key(), it.value());
    return QJsonObject{
        {QStringLiteral("generado"), isoNow()},
        {QStringLiteral("sesiones"), static_cast<qint64>(sessions.size())},
        {QStringLiteral("sesiones_interrumpidas"), interrupted},
        {QStringLiteral("eventos"), events},
        {QStringLiteral("duracion_total_ms"), totalMs},
        {QStringLiteral("inactivo_total_s"), idleS},
        {QStringLiteral("versiones"), QJsonArray::fromStringList(versions)},
        {QStringLiteral("por_dia_ms"), days},
        {QStringLiteral("tiempo_por_pagina_ms"), toJsonArray(sortedDesc(pageMs, 0), "pagina", "ms")},
        {QStringLiteral("transiciones"), toJsonArray(sortedDesc(transitions, 30), "de_a", "veces")},
        {QStringLiteral("acciones"), toJsonArray(sortedDesc(actions, 80), "accion", "veces")},
        {QStringLiteral("atajos"), toJsonArray(sortedDesc(shortcuts, 40), "atajo", "veces")},
        {QStringLiteral("secuencias"), toJsonArray(sortedDesc(bigrams, 40), "secuencia", "veces")},
        {QStringLiteral("ventanas"), winArr},
        {QStringLiteral("problemas"), toJsonArray(sortedDesc(problems, 60), "mensaje", "veces")},
        {QStringLiteral("lista_sesiones"), sessions},
    };
}

QString UsageLog::summaryMarkdown(const QString &dir)
{
    const QJsonObject s = summaryJson(dir);
    QString md;
    QTextStream o(&md);
    o << "# Reporte de uso de Adza PCB Studio\n\n";
    o << "Generado: " << s.value(QStringLiteral("generado")).toString() << "\n\n";
    o << "- Sesiones: " << s.value(QStringLiteral("sesiones")).toInteger() << " (sin cerrar bien: "
      << s.value(QStringLiteral("sesiones_interrumpidas")).toInteger() << ")\n";
    o << "- Tiempo total: " << fmtDuration(s.value(QStringLiteral("duracion_total_ms")).toInteger())
      << " (inactivo: " << fmtDuration(s.value(QStringLiteral("inactivo_total_s")).toInteger() * 1000) << ")\n";
    o << "- Eventos: " << s.value(QStringLiteral("eventos")).toInteger() << "\n";
    QStringList versions;
    for (const auto &v : s.value(QStringLiteral("versiones")).toArray())
        versions << v.toString();
    o << "- Versiones: " << versions.join(QStringLiteral(", ")) << "\n\n";

    auto table = [&o, &s](const char *title, const char *key, const char *col, const char *name, const char *value,
                          bool asTime) {
        const QJsonArray a = s.value(QLatin1String(key)).toArray();
        o << "## " << title << "\n\n";
        if (a.isEmpty()) {
            o << "(sin datos)\n\n";
            return;
        }
        o << "| " << col << " | " << (asTime ? "Tiempo" : "Veces") << " |\n|---|---:|\n";
        for (const auto &v : a) {
            const QJsonObject r = v.toObject();
            QString n = r.value(QLatin1String(name)).toString();
            n.replace(QLatin1Char('|'), QStringLiteral("\\|"));
            const qint64 x = r.value(QLatin1String(value)).toInteger();
            o << "| " << n << " | " << (asTime ? fmtDuration(x) : QString::number(x)) << " |\n";
        }
        o << "\n";
    };
    table("Tiempo por página", "tiempo_por_pagina_ms", "Página", "pagina", "ms", true);
    table("Cambios de página", "transiciones", "De → a", "de_a", "veces", false);
    table("Acciones más usadas", "acciones", "Acción [página]", "accion", "veces", false);
    table("Atajos de teclado", "atajos", "Atajo", "atajo", "veces", false);
    table("Secuencias frecuentes (acción → siguiente)", "secuencias", "Secuencia", "secuencia", "veces", false);

    o << "## Ventanas\n\n";
    const QJsonArray w = s.value(QStringLiteral("ventanas")).toArray();
    if (w.isEmpty())
        o << "(sin datos)\n\n";
    else {
        o << "| Ventana | Veces | Tiempo medio abierta |\n|---|---:|---:|\n";
        for (const auto &v : w) {
            const QJsonObject r = v.toObject();
            o << "| " << r.value(QStringLiteral("titulo")).toString() << " | " << r.value(QStringLiteral("veces")).toInteger()
              << " | " << fmtDuration(r.value(QStringLiteral("promedio_ms")).toInteger()) << " |\n";
        }
        o << "\n";
    }
    table("Errores y avisos", "problemas", "Mensaje", "mensaje", "veces", false);

    o << "## Sesiones\n\n| Inicio | Versión | Duración | Acciones | Cerrada bien |\n|---|---|---:|---:|:---:|\n";
    for (const auto &v : s.value(QStringLiteral("lista_sesiones")).toArray()) {
        const QJsonObject r = v.toObject();
        o << "| " << r.value(QStringLiteral("inicio")).toString().left(19) << " | " << r.value(QStringLiteral("version")).toString()
          << " | " << fmtDuration(r.value(QStringLiteral("duracion_ms")).toInteger()) << " | "
          << r.value(QStringLiteral("acciones")).toInteger() << " | "
          << (r.value(QStringLiteral("cerrada_bien")).toBool() ? "sí" : "no") << " |\n";
    }
    return md;
}

bool UsageLog::exportReport(const QString &dir, const QString &zipPath, QString *error)
{
    auto fail = [error](const QString &m) {
        if (error)
            *error = m;
        return false;
    };
    const QByteArray md = summaryMarkdown(dir).toUtf8();
    const QByteArray js = QJsonDocument(summaryJson(dir)).toJson(QJsonDocument::Indented);
    mz_zip_archive zip{};
    if (!mz_zip_writer_init_heap(&zip, 0, 0))
        return fail(QStringLiteral("No se pudo preparar el ZIP."));
    bool ok = mz_zip_writer_add_mem(&zip, "resumen.md", md.constData(), size_t(md.size()), MZ_DEFAULT_COMPRESSION) &&
              mz_zip_writer_add_mem(&zip, "resumen.json", js.constData(), size_t(js.size()), MZ_DEFAULT_COMPRESSION);
    for (const QString &path : sessionFiles(dir)) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QByteArray data = f.readAll();
        const QByteArray name = (QStringLiteral("sesiones/") + QFileInfo(path).fileName()).toUtf8();
        ok = ok && mz_zip_writer_add_mem(&zip, name.constData(), data.constData(), size_t(data.size()), MZ_DEFAULT_COMPRESSION);
    }
    void *buf = nullptr;
    size_t size = 0;
    ok = ok && mz_zip_writer_finalize_heap_archive(&zip, &buf, &size);
    QByteArray bytes;
    if (ok)
        bytes = QByteArray(static_cast<const char *>(buf), qsizetype(size));
    mz_zip_writer_end(&zip);
    if (buf)
        mz_free(buf);
    if (!ok)
        return fail(QStringLiteral("No se pudo crear el ZIP."));
    QFile out(zipPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(bytes) != bytes.size())
        return fail(QStringLiteral("No se pudo escribir %1.").arg(zipPath));
    return true;
}

} // namespace adza::app
