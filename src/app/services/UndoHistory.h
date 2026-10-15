// SPDX-License-Identifier: MIT
// Deshacer / rehacer del proyecto (Ctrl+Z / Ctrl+Y).
//
// Funciona por instantáneas: tras cada cambio del proyecto (agrupando los que llegan
// seguidos, como arrastrar un deslizador o escribir un número) se guarda el estado
// anterior. Copiar el estado es barato (la geometría y las trayectorias se comparten),
// y al deshacer las operaciones recuperan también sus trayectorias calculadas.
// Los cambios que no hace el usuario (terminar de calcular una operación) no cuentan.
#pragma once

#include "ProjectModel.h"

#include <QByteArray>
#include <QObject>
#include <QTimer>

#include <deque>

namespace adza::app {

class UndoHistory : public QObject {
    Q_OBJECT
public:
    explicit UndoHistory(ProjectModel *model, QObject *parent = nullptr);

    bool canUndo() const;
    bool canRedo() const { return !redo_.empty(); }
    /// Lo que se desharía o reharía (para el texto del menú).
    QString undoText() const;
    QString redoText() const;
    /// Guarda ya el cambio pendiente (sin esperar a que pase el intervalo de agrupación).
    void commit();
    void clear();

public slots:
    void undo();
    void redo();

signals:
    void changed();

private:
    struct Entry {
        ProjectSnapshot state;
        QByteArray key;      ///< lo que el usuario puede cambiar (para saber si hubo cambio real)
        QString label;       ///< qué cambió para llegar al estado siguiente
    };
    void touched(const QString &label);
    QByteArray keyOf(const ProjectSnapshot &s) const;
    void apply(const Entry &e);

    ProjectModel *model_;
    Entry current_;
    std::deque<Entry> undo_, redo_;
    QTimer timer_;
    QString pendingLabel_;
    bool restoring_ = false;
    static constexpr size_t kMaxSteps = 100;
};

} // namespace adza::app
