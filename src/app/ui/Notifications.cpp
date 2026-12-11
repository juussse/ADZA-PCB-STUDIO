// SPDX-License-Identifier: MIT
#include "Notifications.h"
#include "services/UsageLog.h"

#include "Icons.h"
#include "Theme.h"

#include <QEnterEvent>
#include <QGraphicsOpacityEffect>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScopeGuard>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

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

QColor severityColor(Severity s)
{
    switch (s) {
    case Severity::Error: return QColor(0xD6, 0x45, 0x45);
    case Severity::Warning: return QColor(0xD9, 0x90, 0x1A);
    case Severity::Info: break;
    }
    return QColor(0x2E, 0xA0, 0x5C);   // verde, como la barra de progreso de Qt Creator
}

/// Primera línea, recortada para que quepa en la tarjeta.
QString firstLine(const QString &t, int max = 60)
{
    QString s = t.section(QLatin1Char('\n'), 0, 0).trimmed();
    if (s.size() > max)
        s = s.left(max - 1).trimmed() + QStringLiteral("…");
    return s;
}
} // namespace

// ---------------------------------------------------------------------------
NotificationBar::NotificationBar(const QColor &c, QWidget *parent) : QWidget(parent), color_(c)
{
    setFixedHeight(4);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void NotificationBar::setFraction(double f)
{
    f = std::clamp(f, 0.0, 1.0);
    if (std::lround(f * width()) == std::lround(fraction_ * width()))
        return;   // sin cambio visible
    fraction_ = f;
    update();
}

void NotificationBar::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(Qt::NoPen);
    p.setBrush(theme::track());
    p.drawRoundedRect(QRectF(rect()), 2, 2);
    QRectF r = rect();
    r.setWidth(r.width() * fraction_);
    if (r.width() < 0.5)
        return;
    p.setBrush(color_);
    p.drawRoundedRect(r, 2, 2);
}

// ---------------------------------------------------------------------------
Notification::Notification(Severity s, const QString &title, const QString &line, const QString &detail, QWidget *parent)
    : QFrame(parent), severity_(s)
{
    setObjectName(QStringLiteral("notificacion"));
    setAttribute(Qt::WA_StyledBackground, true);
    if (!detail.isEmpty())
        setCursor(Qt::PointingHandCursor);
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(6, 4, 6, 6);
    v->setSpacing(3);
    // Título centrado, como en Qt Creator, y una × discreta a la derecha (con un hueco
    // igual a la izquierda para que el título quede realmente centrado)
    auto *top = new QHBoxLayout;
    top->setSpacing(2);
    auto *spacer = new QWidget;
    spacer->setFixedSize(14, 14);
    titleText_ = title.isEmpty() ? severityWord(s) : title;
    lineText_ = line;
    title_ = new QLabel(titleText_);
    title_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    title_->setObjectName(QStringLiteral("tituloNotificacion"));
    title_->setAlignment(Qt::AlignCenter);
    title_->setTextFormat(Qt::PlainText);
    close_ = new QToolButton;
    close_->setObjectName(QStringLiteral("cerrarNotificacion"));
    close_->setAutoRaise(true);
    close_->setIcon(icons::icon(QStringLiteral("x")));
    close_->setIconSize(QSize(8, 8));
    close_->setFixedSize(14, 14);
    close_->setToolTip(QStringLiteral("Cerrar"));
    close_->setCursor(Qt::ArrowCursor);
    top->addWidget(spacer);
    top->addWidget(title_, 1);
    top->addWidget(close_);
    v->addLayout(top);
    // Barra del color de la gravedad: se vacía hasta que la tarjeta desaparece
    bar_ = new NotificationBar(severityColor(s));
    v->addWidget(bar_);
    line_ = new QLabel(line);
    line_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    line_->setObjectName(QStringLiteral("lineaNotificacion"));
    line_->setAlignment(Qt::AlignCenter);
    line_->setTextFormat(Qt::PlainText);
    line_->setVisible(!line.isEmpty());
    v->addWidget(line_);
    detail_ = new QLabel(detail);
    detail_->setObjectName(QStringLiteral("detalleNotificacion"));
    detail_->setWordWrap(true);
    detail_->setTextFormat(Qt::RichText);
    detail_->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::LinksAccessibleByMouse);
    detail_->setVisible(false);
    v->addWidget(detail_);
    if (!detail.isEmpty())
        setToolTip(QStringLiteral("Clic para ver el detalle"));
    else if (!line.isEmpty())
        setToolTip(line);
    connect(detail_, &QLabel::linkActivated, this, [this](const QString &l) {
        if (l == QLatin1String("historial"))
            emit historyRequested();
    });
    connect(close_, &QToolButton::clicked, this, [this] { emit closed(this); });
    // Informativas: 6 s; avisos: 12 s; errores: hasta cerrarlas (barra llena)
    lifeMs_ = s == Severity::Info ? 6000 : s == Severity::Warning ? 12000 : 0;
    timer_ = new QTimer(this);
    timer_->setInterval(50);
    connect(timer_, &QTimer::timeout, this, &Notification::tick);
    clock_.start();
    if (lifeMs_ > 0)
        timer_->start();
}

void Notification::tick()
{
    if (paused_ || lifeMs_ <= 0)
        return;
    const qint64 used = spentMs_ + clock_.elapsed();
    bar_->setFraction(1.0 - double(used) / lifeMs_);
    // Al final se atenúa antes de irse, como las tareas terminadas de Qt Creator
    const qint64 left = lifeMs_ - used;
    if (left < kFadeMs) {
        if (!fade_) {
            fade_ = new QGraphicsOpacityEffect(this);
            setGraphicsEffect(fade_);
        }
        fade_->setOpacity(std::max(0.15, double(left) / kFadeMs));
    }
    if (used >= lifeMs_) {
        timer_->stop();
        emit closed(this);
    }
}

QString Notification::title() const
{
    return titleText_;
}

void Notification::elide()
{
    // Textos largos terminan en «…» (el completo, en el detalle y en la descripción emergente)
    title_->setText(title_->fontMetrics().elidedText(titleText_, Qt::ElideRight, std::max(20, title_->width())));
    line_->setText(line_->fontMetrics().elidedText(lineText_, Qt::ElideRight, std::max(20, line_->width())));
}

void Notification::resizeEvent(QResizeEvent *e)
{
    QFrame::resizeEvent(e);
    elide();
}

bool Notification::expanded() const
{
    return !detail_->isHidden();
}

void Notification::setExpanded(bool on)
{
    if (detail_->text().isEmpty())
        on = false;
    detail_->setVisible(on);
    line_->setVisible(!on && !lineText_.isEmpty());
    // Mientras se lee no se va
    if (on && !paused_) {
        spentMs_ += clock_.elapsed();
        paused_ = true;
    } else if (!on && paused_ && !underMouse()) {
        paused_ = false;
        clock_.restart();
    }
    if (auto *c = qobject_cast<NotificationCenter *>(parentWidget()))
        c->reposition();
}

void Notification::mouseReleaseEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()))
        setExpanded(!expanded());
    QFrame::mouseReleaseEvent(e);
}

void Notification::enterEvent(QEnterEvent *e)
{
    if (!paused_) {
        spentMs_ += clock_.elapsed();
        paused_ = true;
    }
    // Con el ratón encima vuelve a verse entera y la cuenta se detiene
    if (fade_) {
        setGraphicsEffect(nullptr);
        fade_ = nullptr;
        spentMs_ = std::min<qint64>(spentMs_, lifeMs_ - kFadeMs - 1500);
    }
    QFrame::enterEvent(e);
}

void Notification::leaveEvent(QEvent *e)
{
    if (paused_ && !expanded()) {
        paused_ = false;
        clock_.restart();
    }
    QFrame::leaveEvent(e);
}

// ---------------------------------------------------------------------------
NotificationCenter::NotificationCenter(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("notificaciones"));
    col_ = new QVBoxLayout(this);
    col_->setContentsMargins(0, 0, 0, 0);
    col_->setSpacing(4);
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

void NotificationCenter::place()
{
    // Abajo a la derecha, justo encima de la barra de estado, como en Qt Creator
    if (parentWidget())
        move(parentWidget()->width() - width() - 8, parentWidget()->height() - height() - 8);
}

void NotificationCenter::reposition()
{
    if (!parentWidget())
        return;
    if (layout())
        layout()->activate();
    adjustSize();
    place();
    raise();
}

void NotificationCenter::resizeEvent(QResizeEvent *e)
{
    // La columna crece o encoge al cambiar sus tarjetas: el borde inferior se queda fijo
    QWidget::resizeEvent(e);
    place();
}

void NotificationCenter::setShown(bool on)
{
    shown_ = on;
    setVisible(on && col_->count() > 0);
    if (isVisible())
        reposition();
}

int NotificationCenter::count() const
{
    return col_->count();
}

void NotificationCenter::emitCount()
{
    int errors = 0;
    const auto list = visibleNotifications();
    for (auto *n : list)
        errors += n->severity() == Severity::Error ? 1 : 0;
    emit countChanged(static_cast<int>(list.size()), errors);
}

Notification *NotificationCenter::notify(Severity s, const QString &title, const QString &text, const QString &detail)
{
    // Registro de uso (las que vienen del panel de mensajes ya se anotaron allí)
    if (!fromMessages_ && s != Severity::Info)
        usage(s == Severity::Error ? QStringLiteral("error") : QStringLiteral("aviso"),
              {{QStringLiteral("origen"), QStringLiteral("notificacion")},
               {QStringLiteral("titulo"), title},
               {QStringLiteral("texto"), text.left(400)}});
    const QString line = firstLine(text);
    QString full = detail;
    if (full.isEmpty() && (text.trimmed() != line))
        full = text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"));
    auto *n = new Notification(s, title, line, full, this);
    add(n);
    return n;
}

void NotificationCenter::notifyMessages(const QList<ImportMessage> &msgs)
{
    fromMessages_ = true;
    const auto restore = qScopeGuard([this] { fromMessages_ = false; });
    if (msgs.isEmpty())
        return;
    // Las informativas de una importación no se anuncian (quedan en el historial); una
    // suelta de la aplicación (p. ej. «proyecto guardado») sí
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
    // Se añaden de la menos grave a la más grave: la más grave queda abajo, la más visible
    for (int i = single - 1; i >= 0; --i) {
        const auto &m = sorted[i];
        notify(m.severity, m.file.isEmpty() ? severityWord(m.severity) : QStringLiteral("%1 · %2").arg(severityWord(m.severity), m.file),
               describe(m));
    }
    const int rest = static_cast<int>(sorted.size()) - single;
    if (rest <= 0)
        return;
    // El resto, en una sola tarjeta con la lista al desplegarla
    Severity worst = Severity::Info;
    QStringList items;
    for (int i = single; i < sorted.size(); ++i) {
        const auto &m = sorted[i];
        worst = std::max(worst, m.severity);
        items << QStringLiteral("<span style='color:%1'>●</span> %2%3")
                     .arg(severityColor(m.severity).name(),
                          m.file.isEmpty() ? QString() : QStringLiteral("<b>%1</b>: ").arg(m.file.toHtmlEscaped()),
                          describe(m).toHtmlEscaped());
        if (items.size() >= 25) {
            items << QStringLiteral("…");
            break;
        }
    }
    const QString detail = items.join(QStringLiteral("<br>"))
                           + QStringLiteral("<br><a href='historial'>Abrir el historial de mensajes</a>");
    notify(worst, QStringLiteral("%1 mensaje(s) más").arg(rest), QStringLiteral("Clic para verlos"), detail);
}

void NotificationCenter::add(Notification *n)
{
    connect(n, &Notification::closed, this, [this](Notification *self) {
        col_->removeWidget(self);
        self->hide();
        self->deleteLater();
        if (col_->count() == 0)
            hide();
        else
            reposition();
        emitCount();
    });
    connect(n, &Notification::historyRequested, this, &NotificationCenter::historyRequested);
    n->setFixedWidth(kWidth);
    col_->addWidget(n);   // la más reciente abajo, junto a la barra de estado
    while (col_->count() > kMax) {
        QWidget *old = col_->itemAt(0)->widget();
        col_->removeWidget(old);
        old->hide();
        old->deleteLater();
    }
    if (shown_) {
        show();
        reposition();
    }
    emitCount();
}

QList<Notification *> NotificationCenter::visibleNotifications() const
{
    QList<Notification *> out;
    for (int i = col_->count() - 1; i >= 0; --i)
        if (auto *n = qobject_cast<Notification *>(col_->itemAt(i)->widget()))
            out << n;
    return out;
}

void NotificationCenter::clearAll()
{
    while (col_->count()) {
        QWidget *w = col_->itemAt(0)->widget();
        col_->removeWidget(w);
        w->hide();
        w->deleteLater();
    }
    hide();
    emit countChanged(0, 0);
}

} // namespace adza::app
