// SPDX-License-Identifier: MIT
#include "UndoHistory.h"

#include "ProjectFile.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace adza::app {

UndoHistory::UndoHistory(ProjectModel *model, QObject *parent) : QObject(parent), model_(model)
{
    timer_.setSingleShot(true);
    timer_.setInterval(450);   // cambios seguidos (deslizador, flechas de un campo) = un solo paso
    connect(&timer_, &QTimer::timeout, this, &UndoHistory::commit);
    connect(model_, &ProjectModel::layersReset, this, [this] { touched(QStringLiteral("capas")); });
    connect(model_, &ProjectModel::layerChanged, this, [this](int) { touched(QStringLiteral("capa")); });
    connect(model_, &ProjectModel::boardChanged, this, [this] { touched(QStringLiteral("placa y material")); });
    connect(model_, &ProjectModel::placementChanged, this, [this] { touched(QStringLiteral("colocación del diseño")); });
    connect(model_, &ProjectModel::operationsChanged, this, [this] { touched(QStringLiteral("secuencia de operaciones")); });
    connect(model_, &ProjectModel::operationChanged, this, [this](int) { touched(QStringLiteral("operación")); });
    connect(model_, &ProjectModel::sequenceSettingsChanged, this, [this] { touched(QStringLiteral("secuencia")); });
    connect(model_, &ProjectModel::calibrationChanged, this, [this] { touched(QStringLiteral("calibración")); });
    connect(model_, &ProjectModel::materialChanged, this, [this] { touched(QStringLiteral("material")); });
    connect(model_, &ProjectModel::gcodeChanged, this, [this] { touched(QStringLiteral("programas G-code")); });
    connect(model_, &ProjectModel::jobTransformChanged, this, [this] { touched(QStringLiteral("colocación del programa")); });
    connect(model_, &ProjectModel::sectionsChanged, this, [this] { touched(QStringLiteral("secciones")); });
    connect(model_, &ProjectModel::documentReset, this, &UndoHistory::clear);
    clear();
}

void UndoHistory::clear()
{
    timer_.stop();
    undo_.clear();
    redo_.clear();
    current_.state = model_->snapshot();
    current_.key = keyOf(current_.state);
    current_.label.clear();
    pendingLabel_.clear();
    emit changed();
}

bool UndoHistory::canUndo() const
{
    return !undo_.empty() || timer_.isActive();
}

QString UndoHistory::undoText() const
{
    if (timer_.isActive())
        return pendingLabel_;
    return undo_.empty() ? QString() : undo_.back().label;
}

QString UndoHistory::redoText() const
{
    return redo_.empty() ? QString() : redo_.back().label;
}

QByteArray UndoHistory::keyOf(const ProjectSnapshot &s) const
{
    // Solo lo que cambia el usuario: el estado de cálculo de las operaciones no cuenta
    QJsonArray layers;
    for (const auto &l : s.layers)
        layers.append(QJsonObject{{"n", l.source.name},
                                  {"o", l.source.origin},
                                  {"f", static_cast<int>(l.function)},
                                  {"m", l.functionAssignedManually},
                                  {"c", static_cast<qint64>(l.color.rgba())},
                                  {"a", l.opacity},
                                  {"v", l.visible}});
    QJsonArray ops;
    for (const auto &o : s.ops)
        ops.append(operationToJson(o.spec));
    QJsonArray gcode;
    for (const auto &g : s.gcode)
        gcode.append(QJsonObject{{"n", g.name}, {"h", QString::number(qHash(g.text))}, {"s", g.text.size()},
                                 {"t", jobTransformToJson(g.transform)},
                                 {"g", g.group},
                                 {"tb", QJsonObject{{"on", g.tabs}, {"n", g.tabCount}, {"l", g.tabLength}, {"h", g.tabHeight}}},
                                 {"gt", jobTransformToJson(g.groupTransform)}});
    const QJsonObject root{{"layers", layers},
                           {"board", boardToJson(s.board)},
                           {"placement", placementToJson(s.placement)},
                           {"ops", ops},
                           {"autoPauses", s.seq.autoPauses},
                           {"calib", calibrationToJson(s.calib)},
                           {"material", materialToJson(s.material)},
                           {"gcode", gcode},
                           {"jobTransform", jobTransformToJson(s.jobTransform)}};
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

void UndoHistory::touched(const QString &label)
{
    if (restoring_)
        return;
    if (!timer_.isActive())
        pendingLabel_ = label;
    timer_.start();
    emit changed();
}

void UndoHistory::commit()
{
    timer_.stop();
    ProjectSnapshot s = model_->snapshot();
    QByteArray key = keyOf(s);
    if (key == current_.key) {
        current_.state = std::move(s);   // p. ej. trayectorias recién calculadas: no es un paso
        emit changed();
        return;
    }
    current_.label = pendingLabel_;
    undo_.push_back(std::move(current_));
    while (undo_.size() > kMaxSteps)
        undo_.pop_front();
    redo_.clear();
    current_ = Entry{std::move(s), std::move(key), QString()};
    emit changed();
}

void UndoHistory::apply(const Entry &e)
{
    restoring_ = true;
    model_->restore(e.state);
    restoring_ = false;
    timer_.stop();
}

void UndoHistory::undo()
{
    commit();
    if (undo_.empty())
        return;
    Entry prev = std::move(undo_.back());
    undo_.pop_back();
    Entry cur = std::move(current_);
    cur.label = prev.label;
    redo_.push_back(std::move(cur));
    apply(prev);
    prev.label.clear();
    current_ = std::move(prev);
    emit changed();
}

void UndoHistory::redo()
{
    commit();
    if (redo_.empty())
        return;
    Entry next = std::move(redo_.back());
    redo_.pop_back();
    Entry cur = std::move(current_);
    cur.label = next.label;
    undo_.push_back(std::move(cur));
    apply(next);
    next.label.clear();
    current_ = std::move(next);
    emit changed();
}

} // namespace adza::app
