// SPDX-License-Identifier: MIT
#include "ImportService.h"

#include "ArchiveReader.h"

#include <QFileInfo>

namespace adza::app {

QPainterPath toPainterPath(const geo::Paths &paths)
{
    QPainterPath pp;
    pp.setFillRule(Qt::WindingFill);
    for (const auto &p : paths) {
        if (p.size() < 2)
            continue;
        pp.moveTo(p[0].x, p[0].y);
        for (size_t i = 1; i < p.size(); ++i)
            pp.lineTo(p[i].x, p[i].y);
        pp.closeSubpath();
    }
    return pp;
}

namespace {

QPainterPath strokesToPath(const std::vector<gerber::Stroke> &strokes, bool onlyZeroWidth)
{
    QPainterPath pp;
    for (const auto &s : strokes) {
        if (onlyZeroWidth && s.width > 0)
            continue;
        if (s.points.size() < 2)
            continue;
        pp.moveTo(s.points[0].x, s.points[0].y);
        for (size_t i = 1; i < s.points.size(); ++i)
            pp.lineTo(s.points[i].x, s.points[i].y);
    }
    return pp;
}

QRectF toRect(const geo::BBox &b)
{
    return b.valid ? QRectF(QPointF(b.minX, b.minY), QPointF(b.maxX, b.maxY)) : QRectF();
}

void collect(ImportResult &r, const QString &file, const Diagnostics &d, ImportedLayer &layer)
{
    for (const auto &x : d) {
        r.messages.append({x.severity, file, x.line, QString::fromStdString(x.message)});
        if (x.severity == Severity::Warning)
            ++layer.warningCount;
        else if (x.severity == Severity::Error)
            ++layer.errorCount;
    }
}

bool isLikelyBinary(const QByteArray &data)
{
    const qsizetype n = std::min<qsizetype>(data.size(), 2048);
    for (qsizetype i = 0; i < n; ++i)
        if (data[i] == '\0')
            return true;
    return false;
}

} // namespace

ImportResult importFiles(const QStringList &paths, const std::atomic_bool *cancel)
{
    ImportResult r;
    for (const QString &path : paths) {
        QString err;
        const QList<SourceFile> files = readInput(path, err);
        if (!err.isEmpty())
            r.messages.append({Severity::Error, QFileInfo(path).fileName(), 0, err});
        ImportResult part = importSources(files, cancel);
        r.layers.append(part.layers);
        r.messages.append(part.messages);
        if (part.cancelled) {
            r.cancelled = true;
            break;
        }
    }
    if (!r.cancelled)
        r.messages.append(mirroredLayerMessages(r.layers));
    return r;
}

QList<ImportMessage> mirroredLayerMessages(const QList<ImportedLayer> &layers)
{
    // Capas exportadas «en espejo» desde el CAM (p. ej. Eagle con Mirror en las capas
    // inferiores y los taladros): quedan reflejadas en X = 0 respecto al contorno.
    QRectF outline;
    for (const auto &l : layers)
        if (l.detected.function == layers::LayerFunction::BoardOutline) {
            const QRectF b = l.centerlineBounds.isValid() && !l.centerlineBounds.isEmpty() ? l.centerlineBounds : l.bounds;
            outline = outline.isNull() ? b : outline.united(b);
        }
    QList<ImportMessage> out;
    if (outline.isNull() || outline.width() <= 0 || outline.height() <= 0)
        return out;
    auto area = [](const QRectF &r) { return r.isValid() ? r.width() * r.height() : 0.0; };
    for (const auto &l : layers) {
        using F = layers::LayerFunction;
        const F f = l.detected.function;
        const bool relevant = f == F::TopCopper || f == F::BottomCopper || f == F::Drill || f == F::DrillPlated
                              || f == F::DrillNonPlated || f == F::BottomSolderMask || f == F::BottomSilkscreen;
        const QRectF b = l.bounds;
        if (!relevant || area(b) <= 0)
            continue;
        const QRectF mirrored(-b.right(), b.top(), b.width(), b.height());
        const double inside = area(b.intersected(outline)) / area(b);
        const double insideMirrored = area(mirrored.intersected(outline)) / area(b);
        if (inside < 0.2 && insideMirrored > 0.8)
            out.append({Severity::Warning, l.name, 0,
                        QStringLiteral("Esta capa parece exportada en espejo (reflejada en X = 0): queda fuera del "
                                       "contorno de la placa y su reflejo encaja en él. Vuelva a exportarla sin la "
                                       "opción «Mirror» en el CAM (Eagle / Fusion).")});
    }
    return out;
}

ImportResult importSources(const QList<SourceFile> &files, const std::atomic_bool *cancel)
{
    ImportResult r;
    {
        for (const SourceFile &sf : files) {
            if (cancel && cancel->load()) {
                r.cancelled = true;
                return r;
            }
            if (isLikelyBinary(sf.data)) {
                r.messages.append({Severity::Info, sf.name, 0,
                                   QStringLiteral("Archivo binario omitido (no es Gerber ni Excellon)")});
                continue;
            }
            const std::string content = sf.data.toStdString();
            const std::string name = sf.name.toStdString();

            ImportedLayer layer;
            layer.name = sf.name;
            layer.origin = sf.origin;
            layer.raw = sf.data;

            layers::ClassifierInput ci;
            ci.fileName = name;

            if (excellon::looksLikeExcellon(content)) {
                auto d = std::make_shared<excellon::DrillLayer>(excellon::parseExcellon(content, name));
                layer.format = SourceFormat::Excellon;
                ci.kind = layers::SourceKind::Excellon;
                ci.drillPlatingHint = d->filePlating == excellon::Plating::Plated      ? 1
                                    : d->filePlating == excellon::Plating::NonPlated ? 2
                                                                                     : 0;
                layer.fill = toPainterPath(d->toPolygons());
                QPainterPath slotLines;
                for (const auto &s : d->slotPaths) {
                    if (s.path.size() < 2)
                        continue;
                    slotLines.moveTo(s.path[0].x, s.path[0].y);
                    for (size_t i = 1; i < s.path.size(); ++i)
                        slotLines.lineTo(s.path[i].x, s.path[i].y);
                }
                layer.hairlines = slotLines;
                layer.bounds = toRect(d->bounds);
                collect(r, sf.name, d->diagnostics, layer);
                if (d->hits.empty() && d->slotPaths.empty())
                    r.messages.append({Severity::Warning, sf.name, 0,
                                       QStringLiteral("El archivo de taladros no contiene perforaciones")});
                layer.drill = std::move(d);
            } else if (gerber::looksLikeGerber(content)) {
                auto g = std::make_shared<gerber::GerberLayer>(gerber::parseGerber(content, name));
                layer.format = SourceFormat::Gerber;
                ci.kind = layers::SourceKind::Gerber;
                ci.fileAttributes = g->fileAttributes;
                ci.imageName = !g->imageName.empty() ? g->imageName : g->layerName;
                layer.fill = toPainterPath(g->darkArea);
                layer.hairlines = strokesToPath(g->strokes, true);
                layer.bounds = toRect(g->bounds);
                geo::BBox cb;
                for (const auto &st : g->strokes)
                    cb.extend(geo::bounds(st.points));
                layer.centerlineBounds = cb.valid ? toRect(cb) : layer.bounds;
                collect(r, sf.name, g->diagnostics, layer);
                if (g->darkArea.empty() && g->strokes.empty())
                    r.messages.append({Severity::Warning, sf.name, 0,
                                       QStringLiteral("La capa no contiene geometría")});
                if (g->fileAttribute("FilePolarity") == "Negative")
                    r.messages.append({Severity::Warning, sf.name, 0,
                                       QStringLiteral("Capa de polaridad negativa (X2): lo dibujado es lo que se elimina")});
                layer.gerber = std::move(g);
            } else {
                r.messages.append({Severity::Info, sf.name, 0,
                                   QStringLiteral("Omitido: no se reconoce como Gerber ni Excellon")});
                continue;
            }

            layer.detected = layers::classify(ci);
            if (layer.detected.function == layers::LayerFunction::Unknown)
                r.messages.append({Severity::Warning, sf.name, 0,
                                   QString::fromStdString(layer.detected.reason)});
            r.layers.append(std::move(layer));
        }
    }
    return r;
}

} // namespace adza::app
