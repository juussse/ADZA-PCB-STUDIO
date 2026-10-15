// SPDX-License-Identifier: MIT
// Notificaciones en burbujas (arriba a la derecha de la ventana), en lugar de un panel
// fijo de mensajes: título breve del color de su gravedad, una línea de texto y un botón
// para desplegar el detalle. Las informativas se van solas; los avisos tardan más y los
// errores se quedan hasta cerrarlos. El historial completo sigue en Ver → Historial de mensajes.
#pragma once

#include "services/ImportService.h"

#include <QFrame>
#include <QList>
#include <QPointer>

class QLabel;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace adza::app {

class Notification : public QFrame {
    Q_OBJECT
public:
    Notification(Severity s, const QString &title, const QString &line, const QString &detail, QWidget *parent = nullptr);
    Severity severity() const { return severity_; }
    QString title() const;
    bool expanded() const;
    void setExpanded(bool on);

signals:
    void closed(Notification *self);
    void historyRequested();

protected:
    void enterEvent(QEnterEvent *e) override;
    void leaveEvent(QEvent *e) override;

private:
    Severity severity_;
    QLabel *title_, *line_, *detail_;
    QToolButton *expand_;
    QTimer *timer_;
    int lifeMs_;
};

class NotificationCenter : public QWidget {
    Q_OBJECT
public:
    explicit NotificationCenter(QWidget *parent);

    /// Una notificación suelta.
    Notification *notify(Severity s, const QString &title, const QString &text, const QString &detail = QString());
    /// Mensajes de una importación o validación: los más graves sueltos y el resto agrupado.
    void notifyMessages(const QList<ImportMessage> &msgs);
    QList<Notification *> visibleNotifications() const;
    void clearAll();
    /// Recoloca la columna de burbujas en la esquina superior derecha del padre.
    void reposition();

signals:
    void historyRequested();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void add(Notification *n);
    QVBoxLayout *col_;
    int top_ = 64;
    static constexpr int kMax = 5;
    static constexpr int kWidth = 360;
};

} // namespace adza::app
