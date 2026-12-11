// SPDX-License-Identifier: MIT
// Notificaciones al estilo de Qt Creator: tarjetas compactas apiladas abajo a la derecha,
// con el título centrado y una barra fina del color de su gravedad que se va vaciando
// hasta que la tarjeta desaparece (los errores no se van solos: barra llena). Un clic
// despliega el detalle. Un botón de la barra de estado las muestra u oculta, y el
// historial completo está en Ver → Historial de mensajes.
#pragma once

#include "services/ImportService.h"

#include <QElapsedTimer>
#include <QFrame>
#include <QList>

class QGraphicsOpacityEffect;
class QLabel;
class QTimer;
class QToolButton;
class QVBoxLayout;

namespace adza::app {

/// Barra fina: la parte que queda (1 = llena) en el color de la notificación.
class NotificationBar : public QWidget {
public:
    explicit NotificationBar(const QColor &c, QWidget *parent = nullptr);
    void setFraction(double f);
    QSize sizeHint() const override { return {100, 4}; }

protected:
    void paintEvent(QPaintEvent *) override;

private:
    QColor color_;
    double fraction_ = 1;
};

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
    void mouseReleaseEvent(QMouseEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    void tick();
    void elide();
    QString titleText_, lineText_;
    Severity severity_;
    QLabel *title_, *line_, *detail_;
    QToolButton *close_;
    NotificationBar *bar_;
    QTimer *timer_;
    QElapsedTimer clock_;
    int lifeMs_;
    qint64 spentMs_ = 0;       ///< tiempo ya consumido (se detiene con el ratón encima)
    bool paused_ = false;
    QGraphicsOpacityEffect *fade_ = nullptr;
    static constexpr int kFadeMs = 900;
};

class NotificationCenter : public QWidget {
    Q_OBJECT
public:
    explicit NotificationCenter(QWidget *parent);

    /// Una notificación suelta.
    Notification *notify(Severity s, const QString &title, const QString &text, const QString &detail = QString());
    /// Mensajes de una importación o validación: los más graves sueltos y el resto agrupado.
    void notifyMessages(const QList<ImportMessage> &msgs);
    /// De la más reciente a la más antigua.
    QList<Notification *> visibleNotifications() const;
    void clearAll();
    /// Recoloca la columna en la esquina inferior derecha del padre.
    void reposition();
    /// Mostrar u ocultar las tarjetas (el botón de la barra de estado).
    void setShown(bool on);
    bool shown() const { return shown_; }
    int count() const;

signals:
    void historyRequested();
    void countChanged(int count, int errors);

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;

private:
    bool fromMessages_ = false;   ///< avisos del panel de mensajes (ya anotados en el registro de uso)
    void place();
    void add(Notification *n);
    void emitCount();
    QVBoxLayout *col_;
    bool shown_ = true;
    static constexpr int kMax = 6;
    static constexpr int kWidth = 230;
};

} // namespace adza::app
