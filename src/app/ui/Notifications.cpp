// SPDX-License-Identifier: MIT
#include "Notifications.h"

#include "Icons.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace adza::app {

namespace {
QString severityWord(Severity s)
{
    switch (s) {
    case Severity::Error: return QStringLiteral("Error");
    case Severity::Warning: return QStringLiteral("Aviso");
    case Severity::Info: break;
    }
    return QStringLiteral("Información");
}

QString severityColor(Severity s)
{
    switch (s) {
    case Severity::Error: return QStringLiteral("#D64545");
    case Severity::Warning: return QStringLiteral("#D9901A");
    case Severity::Info: break;
    }
    return QStringLiteral("#3A7BD5");
}

/// Primera frase o línea, para el título o la línea breve.
QString firstLine(const QString &t, int max = 90)
{
    QString s = t.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (s.size() > max)
        s = s.left(max - 1).trimmed() + QStringLiteral("…");
    return s;
}
} // namespace

// ---------------------------------------------------------------------------
Notification::Notification(Severity s, const QString &title, const QString &line, const QString &detail, QWidget *parent)
    : QFrame(parent), severity_(s)
{
    setObjectName(QStringLiteral("notificacion"));
    setAttribute(Qt::WA_StyledBackground, true);
    setStyleSheet(QStringLiteral("QFrame#notificacion { border-left: 4px solid %1; }").arg(severityColor(s)));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(10, 6, 6, 7);
    v->setSpacing(2);
    auto *top = new QHBoxLayout;
    top->setSpacing(4);
    title_ = new QLabel(title.isEmpty() ? severityWord(s) : title);
    title_->setObjectName(QStringLiteral("tituloNotificacion"));
    title_->setStyleSheet(QStringLiteral("color: %1; font-weight: 700;").arg(severityColor(s)));
    title_->setTextFormat(Qt::PlainText);
    expand_ = new QToolButton;
    expand_->setObjectName(QStringLiteral("detalleNotificacion"));
    expand_->setAutoRaise(true);
    expand_->setIcon(icons::icon(QStringLiteral("down")));
    expand_->setIconSize(QSize(14, 14));
    expand_->setToolTip(QStringLiteral("Ver el detalle"));
    auto *close = new QToolButton;
    close->setObjectName(QStringLiteral("cerrarNotificacion"));
    close->setAutoRaise(true);
    close->setIcon(icons::icon(QStringLiteral("x")));
    close->setIconSize(QSize(12, 12));
    close->setToolTip(QStringLiteral("Cerrar"));
    top->addWidget(title_, 1);
    top->addWidget(expand_);
    top->addWidget(close);
    v->addLayout(top);
    line_ = new QLabel(line);
    line_->setObjectName(QStringLiteral("textoSecundario"));
    line_->setTextFormat(Qt::PlainText);
    line_->setWordWrap(false);
    v->addWidget(line_);
    detail_ = new QLabel(detail);
    detail_->setWordWrap(true);
    detail_->setTextFormat(Qt::RichText);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    detail_->setVisible(false);
    v->addWidget(detail_);
    expand_->setVisible(!detail.isEmpty());
    connect(detail_, &QLabel::linkActivated, this, [this](const QString &l) {
        if (l == QLatin1String("historial"))
            emit historyRequested();
    });
    connect(expand_, &QToolButton::clicked, this, [this] { setExpanded(!expanded()); });
    connect(close, &QToolButton::clicked, this, [this] { emit closed(this); });
    // Informativas: 6 s; avisos: 12 s; errores: hasta cerrarlas
    lifeMs_ = s == Severity::Info ? 6000 : s == Severity::Warning ? 12000 : 0;
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, [this] { emit closed(this); });
    if (lifeMs_ > 0)
        timer_->start(lifeMs_);
}

QString Notification::title() const
{
    return title_->text();
}

bool Notification::expanded() const
{
    return !detail_->isHidden();
}

void Notification::setExpanded(bool on)
{
    detail_->setVisible(on);
    line_->setVisible(!on);
    expand_->setIcon(icons::icon(on ? QStringLiteral("up") : QStringLiteral("down")));
    expand_->setToolTip(on ? QStringLiteral("Ocultar el detalle") : QStringLiteral("Ver el detalle"));
    if (on)
        timer_->stop();   // mientras se lee no desaparece
    else if (lifeMs_ > 0)
        timer_->start(lifeMs_);
    if (parentWidget())
        parentWidget()->adjustSize();
}

void Notification::enterEvent(QEnterEvent *e)
{
    timer_->stop();
    QFrame::enterEvent(e);
}

void Notification::leaveEvent(QEvent *e)
{
    if (lifeMs_ > 0 && !expanded())
        timer_->start(lifeMs_ / 2);
    QFrame::leaveEvent(e);
}

// ---------------------------------------------------------------------------
NotificationCenter::NotificationCenter(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("notificaciones"));
    col_ = new QVBoxLayout(this);
    col_->setContentsMargins(0, 0, 0, 0);
    col_->setSpacing(6);
    col_->setSizeConstraint(QLayout::SetFixedSize);
    setAttribute(Qt::WA_TranslucentBackground);
    if (parent)
        parent->installEventFilter(this);
    hide();
}

bool NotificationCenter::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && (e->type() == QEvent::Resize || e->type() == QEvent::Show))
        reposition();
    return QWidget::eventFilter(o, e);
}

void NotificationCenter::reposition()
{
    if (!parentWidget())
        return;
    adjustSize();
    move(parentWidget()->width() - width() - 14, top_);
    raise();
}

Notification *NotificationCenter::notify(Severity s, const QString &title, const QString &text, const QString &detail)
{
    const QString line = firstLine(text);
    QString full = detail;
    if (full.isEmpty() && (text.size() > line.size() || text.contains(QLatin1Char('\n'))))
        full = text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    auto *n = new Notification(s, title, line, full, this);
    add(n);
    return n;
}

void NotificationCenter::notifyMessages(const QList<ImportMessage> &msgs)
{
    if (msgs.isEmpty())
        return;
    // Las informativas de una importación no se anuncian (quedan en el historial); una
    // suelta (p. ej. «proyecto guardado») sí
    QList<ImportMessage> sorted;
    for (const auto &m : msgs)
        if (m.severity != Severity::Info || (msgs.size() == 1 && m.file.isEmpty()))
            sorted << m;
    if (sorted.isEmpty())
        return;
    // Los más graves primero
    std::stable_sort(sorted.begin(), sorted.end(),
                     [](const ImportMessage &a, const ImportMessage &b) { return int(a.severity) > int(b.severity); });
    auto describe = [](const ImportMessage &m) {
        QString t = m.text;
        if (m.line > 0)
            t += QStringLiteral(" (línea %1)").arg(m.line);
        return t;
    };
    const int single = sorted.size() <= 3 ? static_cast<int>(sorted.size()) : 2;
    for (int i = 0; i < single; ++i) {
        const auto &m = sorted[i];
        notify(m.severity, m.file.isEmpty() ? QString() : QStringLiteral("%1 · %2").arg(severityWord(m.severity), m.file),
               describe(m));
    }
    const int rest = static_cast<int>(sorted.size()) - single;
    if (rest <= 0)
        return;
    // El resto, en una sola burbuja con la lista al desplegarla
    Severity worst = Severity::Info;
    QStringList items;
    for (int i = single; i < sorted.size(); ++i) {
        const auto &m = sorted[i];
        worst = std::max(worst, m.severity);
        items << QStringLiteral("<span style='color:%1'>●</span> %2%3")
                     .arg(severityColor(m.severity),
                          m.file.isEmpty() ? QString() : QStringLiteral("<b>%1</b>: ").arg(m.file.toHtmlEscaped()),
                          describe(m).toHtmlEscaped());
        if (items.size() >= 25) {
            items << QStringLiteral("…");
            break;
        }
    }
    const QString detail = items.join(QStringLiteral("<br>"))
                           + QStringLiteral("<br><a href='historial'>Abrir el historial de mensajes</a>");
    notify(worst, QStringLiteral("%1 mensaje(s) más").arg(rest), QStringLiteral("Despliegue para verlos"), detail);
}

void NotificationCenter::add(Notification *n)
{
    connect(n, &Notification::closed, this, [this](Notification *self) {
        col_->removeWidget(self);
        self->deleteLater();
        if (col_->count() == 0)
            hide();
        else
            reposition();
    });
    connect(n, &Notification::historyRequested, this, &NotificationCenter::historyRequested);
    n->setFixedWidth(kWidth);
    col_->insertWidget(0, n);   // la más reciente arriba
    while (col_->count() > kMax) {
        QWidget *old = col_->itemAt(col_->count() - 1)->widget();
        col_->removeWidget(old);
        old->deleteLater();
    }
    show();
    reposition();
}

QList<Notification *> NotificationCenter::visibleNotifications() const
{
    QList<Notification *> out;
    for (int i = 0; i < col_->count(); ++i)
        if (auto *n = qobject_cast<Notification *>(col_->itemAt(i)->widget()))
            out << n;
    return out;
}

void NotificationCenter::clearAll()
{
    while (col_->count()) {
        QWidget *w = col_->itemAt(0)->widget();
        col_->removeWidget(w);
        w->deleteLater();
    }
    hide();
}

} // namespace adza::app
