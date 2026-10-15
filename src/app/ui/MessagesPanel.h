// SPDX-License-Identifier: MIT
// Panel de mensajes (avisos y errores de importación y validación).
#pragma once

#include "services/ImportService.h"

#include <QWidget>

class QComboBox;
class QLabel;
class QTreeWidget;

namespace adza::app {

class MessagesPanel : public QWidget {
    Q_OBJECT
public:
    explicit MessagesPanel(QWidget *parent = nullptr);

    void addMessages(const QList<ImportMessage> &msgs);
    void addMessage(Severity s, const QString &file, const QString &text);
    void clear();

    int errorCount() const { return errors_; }
    int warningCount() const { return warnings_; }

signals:
    void countsChanged(int errors, int warnings);
    /// Mensajes recién añadidos (para las notificaciones en burbuja).
    void added(const QList<ImportMessage> &msgs);

private:
    void applyFilter();
    QTreeWidget *tree_;
    QComboBox *filter_;
    QLabel *summary_;
    int errors_ = 0, warnings_ = 0;
};

} // namespace adza::app
