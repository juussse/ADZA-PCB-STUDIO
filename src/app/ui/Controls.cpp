// SPDX-License-Identifier: MIT
#include "Controls.h"
#include <QScrollBar>
#include <QTimer>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QWheelEvent>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFontDialog>
#include <QGuiApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QProgressDialog>
#include <QScreen>

#include "Theme.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QPushButton>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>
#include "Icons.h"

#include <algorithm>
#include <cmath>

namespace adza::app {

// ===========================================================================
// JogPad
// ===========================================================================
static void fitDialog(QWidget *w);

namespace {
class WheelGuard : public QObject {
public:
    using QObject::QObject;
    bool eventFilter(QObject *o, QEvent *e) override
    {
        if (e->type() == QEvent::Show && o->isWidgetType()) {
            fitDialog(static_cast<QWidget *>(o));
            return false;
        }
        if ((e->type() != QEvent::Wheel && e->type() != QEvent::Polish) || !o->isWidgetType())
            return false;
        auto *w = static_cast<QWidget *>(o);
        const bool valueWidget = qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w)
                                 || (qobject_cast<QAbstractSlider *>(w) && !qobject_cast<QScrollBar *>(w));
        if (!valueWidget)
            return false;
        if (e->type() == QEvent::Polish) {
            // Que la rueda no les dé el foco (Qt lo haría antes de entregarla): solo el clic o el tabulador
            if ((w->focusPolicy() & Qt::WheelFocus) == Qt::WheelFocus)
                w->setFocusPolicy(Qt::StrongFocus);
            return false;
        }
        if (w->hasFocus())
            return false;
        // Sin foco: la rueda va al área desplazable que lo contiene (si hay)
        for (QWidget *p = w->parentWidget(); p; p = p->parentWidget()) {
            if (auto *area = qobject_cast<QAbstractScrollArea *>(p)) {
                auto *we = static_cast<QWheelEvent *>(e);
                const QPointF pos = area->viewport()->mapFromGlobal(we->globalPosition());
                QWheelEvent copy(pos, we->globalPosition(), we->pixelDelta(), we->angleDelta(), we->buttons(),
                                 we->modifiers(), we->phase(), we->inverted(), we->source());
                QCoreApplication::sendEvent(area->viewport(), &copy);
                return true;
            }
        }
        return true;   // nada que desplazar: simplemente no cambia el valor
    }
};
} // namespace

/// Ventanas emergentes propias: que quepan en la pantalla en la que se abren. Si su
/// contenido no cabe, se desplaza (los botones Aceptar/Cancelar quedan siempre a la vista).
static void fitDialog(QWidget *w)
{
    auto *dlg = qobject_cast<QDialog *>(w);
    if (!dlg || !dlg->isWindow() || qobject_cast<QMessageBox *>(dlg) || qobject_cast<QFileDialog *>(dlg)
        || qobject_cast<QProgressDialog *>(dlg) || qobject_cast<QInputDialog *>(dlg) || qobject_cast<QColorDialog *>(dlg)
        || qobject_cast<QFontDialog *>(dlg))
        return;
    QScreen *scr = dlg->screen() ? dlg->screen() : QGuiApplication::primaryScreen();
    if (!scr)
        return;
    const QRect avail = scr->availableGeometry();
    const int frameW = std::max(0, dlg->frameGeometry().width() - dlg->width());
    const int frameH = std::max(30, dlg->frameGeometry().height() - dlg->height());
    const int maxW = std::max(320, avail.width() - frameW - 24);
    const int maxH = std::max(240, avail.height() - frameH - 24);
    if (!dlg->property("adzaAjustada").toBool()) {
        dlg->setProperty("adzaAjustada", true);
        const QSize need = dlg->sizeHint().expandedTo(dlg->minimumSizeHint()).expandedTo(dlg->minimumSize());
        if ((need.height() > maxH || need.width() > maxW) && dlg->layout()) {
            QLayout *old = dlg->layout();
            QDialogButtonBox *box = nullptr;
            for (int i = 0; i < old->count(); ++i)
                if (auto *b = qobject_cast<QDialogButtonBox *>(old->itemAt(i)->widget()))
                    box = b;
            if (box)
                old->removeWidget(box);
            const QMargins m = old->contentsMargins();
            auto *inner = new QWidget;
            inner->setLayout(old);   // el contenido pasa a la zona desplazable
            auto *area = new QScrollArea;
            area->setObjectName(QStringLiteral("contenidoDesplazable"));
            area->setWidget(inner);
            area->setWidgetResizable(true);
            area->setFrameShape(QFrame::NoFrame);
            auto *nl = new QVBoxLayout(dlg);
            nl->setContentsMargins(0, 0, 0, box ? m.bottom() : 0);
            nl->addWidget(area, 1);
            if (box) {
                auto *bl = new QHBoxLayout;
                bl->setContentsMargins(m.left(), 6, m.right(), 0);
                bl->addWidget(box);
                nl->addLayout(bl);
            }
        }
        dlg->setMinimumSize(std::min(dlg->minimumWidth(), maxW), std::min(dlg->minimumHeight(), maxH));
    }
    // Tamaño y posición dentro de la pantalla (centrada sobre la ventana principal si cabe)
    QSize sz = dlg->size().boundedTo(QSize(maxW, maxH));
    if (sz != dlg->size())
        dlg->resize(sz);
    QRect g = dlg->frameGeometry();
    if (g.width() <= 0 || g.height() <= 0)
        return;
    QPoint tl = g.topLeft();
    tl.setX(std::clamp(tl.x(), avail.left(), std::max(avail.left(), avail.right() - g.width() + 1)));
    tl.setY(std::clamp(tl.y(), avail.top(), std::max(avail.top(), avail.bottom() - g.height() + 1)));
    if (tl != g.topLeft())
        dlg->move(tl);
}

void installWheelGuard()
{
    static WheelGuard *guard = nullptr;
    if (guard || !qApp)
        return;
    guard = new WheelGuard(qApp);
    qApp->installEventFilter(guard);
}

GeometryShield::GeometryShield(QLabel *child, const QString &sample, QWidget *parent)
    : QWidget(parent), label_(child), sample_(sample)
{
    child->setParent(this);
    setSizePolicy(child->sizePolicy());
    child->setGeometry(rect());
}

QSize GeometryShield::sizeHint() const
{
    const QFontMetrics fm = label_->fontMetrics();
    const QMargins m = label_->contentsMargins();
    const int fw = 2 * label_->frameWidth() + 2 * std::max(0, label_->margin());
    const int w = fm.horizontalAdvance(sample_.isEmpty() ? QStringLiteral("—") : sample_) + m.left() + m.right() + fw + 2;
    const int h = fm.height() + m.top() + m.bottom() + fw;
    return {w, h};
}

QSize GeometryShield::minimumSizeHint() const
{
    const QSize h = sizeHint();
    return sizePolicy().horizontalPolicy() == QSizePolicy::Ignored ? QSize(10, h.height()) : h;
}

void GeometryShield::resizeEvent(QResizeEvent *)
{
    label_->setGeometry(rect());
}

FitScrollArea::FitScrollArea(QWidget *content, int minHeight, QWidget *parent)
    : QScrollArea(parent), minHeight_(minHeight)
{
    setWidget(content);
    setWidgetResizable(true);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
}

QSize FitScrollArea::sizeHint() const
{
    const QSize h = widget() ? widget()->sizeHint().expandedTo(widget()->minimumSizeHint()) : QSize();
    return h + QSize(2 * frameWidth(), 2 * frameWidth());
}

QSize FitScrollArea::minimumSizeHint() const
{
    const int w = widget() ? widget()->minimumSizeHint().width() + verticalScrollBar()->sizeHint().width() : 0;
    return {w, minHeight_};
}

JogPad::JogPad(bool machineHome, QWidget *parent) : QWidget(parent)
{
    // Rejilla 3 × 3: Y+ / Z+ arriba, X− · origen · X+ en el centro, Y− / Z− abajo
    auto *g = new QGridLayout(this);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(5);
    auto make = [this](const QString &t, const QString &name, const QString &tip) {
        auto *b = new QPushButton(t, this);
        b->setObjectName(name);
        b->setToolTip(tip);
        b->setProperty("jog", true);
        b->setMinimumSize(44, 30);
        b->setMaximumWidth(72);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setCursor(Qt::PointingHandCursor);
        return b;
    };
    yp_ = make(QStringLiteral("Y+"), QStringLiteral("moverYmas"), QStringLiteral("Mover Y hacia atrás un paso"));
    ym_ = make(QStringLiteral("Y−"), QStringLiteral("moverYmenos"), QStringLiteral("Mover Y hacia delante un paso"));
    xp_ = make(QStringLiteral("X+"), QStringLiteral("moverXmas"), QStringLiteral("Mover X a la derecha un paso"));
    xm_ = make(QStringLiteral("X−"), QStringLiteral("moverXmenos"), QStringLiteral("Mover X a la izquierda un paso"));
    zp_ = make(QStringLiteral("Z+"), QStringLiteral("moverZmas"), QStringLiteral("Subir Z un paso"));
    zm_ = make(QStringLiteral("Z−"), QStringLiteral("moverZmenos"), QStringLiteral("Bajar Z un paso"));
    if (machineHome) {
        center_ = make(QString(), QStringLiteral("origenMaquina"),
                       QStringLiteral("Home: búsqueda del origen de la máquina con los finales de carrera ($H)"));
        // Cero de trabajo: la misma casa con «work» debajo, abajo a la izquierda
        work_ = new QToolButton(this);
        work_->setObjectName(QStringLiteral("irOrigen"));
        work_->setToolTip(QStringLiteral("Ir al cero de trabajo X0 Y0 (sube antes a la altura segura)"));
        work_->setProperty("jog", true);
        work_->setText(QStringLiteral("work"));
        work_->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        work_->setIconSize(QSize(15, 15));
        work_->setMinimumSize(44, 30);
        work_->setMaximumWidth(72);
        work_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        work_->setCursor(Qt::PointingHandCursor);
        g->addWidget(work_, 2, 0);
        connect(work_, &QToolButton::clicked, this, &JogPad::home);
    } else {
        center_ = make(QString(), QStringLiteral("irOrigen"), QStringLiteral("Ir al origen de trabajo X0 Y0"));
    }
    center_->setIconSize(QSize(18, 18));
    refreshIcons();
    g->addWidget(yp_, 0, 1);
    g->addWidget(zp_, 0, 2);
    g->addWidget(xm_, 1, 0);
    g->addWidget(center_, 1, 1);
    g->addWidget(xp_, 1, 2);
    g->addWidget(ym_, 2, 1);
    g->addWidget(zm_, 2, 2);
    for (int col = 0; col < 3; ++col)
        g->setColumnStretch(col, 1);
    connect(yp_, &QPushButton::clicked, this, [this] { emit jog(0, 1); });
    connect(ym_, &QPushButton::clicked, this, [this] { emit jog(0, -1); });
    connect(xp_, &QPushButton::clicked, this, [this] { emit jog(1, 0); });
    connect(xm_, &QPushButton::clicked, this, [this] { emit jog(-1, 0); });
    connect(zp_, &QPushButton::clicked, this, [this] { emit jogZ(1); });
    connect(zm_, &QPushButton::clicked, this, [this] { emit jogZ(-1); });
    if (machineHome)
        connect(center_, &QPushButton::clicked, this, &JogPad::machineHome);
    else
        connect(center_, &QPushButton::clicked, this, &JogPad::home);
}

void JogPad::refreshIcons()
{
    center_->setIcon(icons::icon(QStringLiteral("home"), theme::accent()));
    if (work_)
        work_->setIcon(icons::icon(QStringLiteral("home"), theme::accent()));
}

void JogPad::changeEvent(QEvent *e)
{
    // Al cambiar de tema, la casa se vuelve a dibujar con el color nuevo
    if (e->type() == QEvent::StyleChange || e->type() == QEvent::PaletteChange)
        refreshIcons();
    QWidget::changeEvent(e);
}

// ===========================================================================
// StepIndicator
// ===========================================================================
StepIndicator::StepIndicator(const QStringList &steps, QWidget *parent)
    : QWidget(parent), steps_(steps), states_(steps.size(), State::Pending)
{
    setCursor(Qt::PointingHandCursor);
    setMouseTracking(false);
}

void StepIndicator::setState(int step, State s)
{
    if (step < 0 || step >= count() || states_[step] == s)
        return;
    states_[step] = s;
    update();
}

QSize StepIndicator::sizeHint() const
{
    return {120 * count(), 58};
}

QSize StepIndicator::minimumSizeHint() const
{
    return {70 * count(), 58};
}

QRectF StepIndicator::stepRect(int i) const
{
    const double w = static_cast<double>(width()) / std::max(1, count());
    return QRectF(i * w, 0, w, height());
}

void StepIndicator::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor prim = theme::primary(), txt = theme::text(), mut = theme::muted(), bor = theme::border();
    const double rad = 12;
    const double cy = 16;
    // Líneas entre pasos
    for (int i = 0; i + 1 < count(); ++i) {
        const QRectF a = stepRect(i), b = stepRect(i + 1);
        p.setPen(QPen(states_[i] == State::Done ? prim : bor, 2));
        p.drawLine(QPointF(a.center().x() + rad + 4, cy), QPointF(b.center().x() - rad - 4, cy));
    }
    QFont f = font();
    for (int i = 0; i < count(); ++i) {
        const QRectF r = stepRect(i);
        const QPointF c(r.center().x(), cy);
        const State s = states_[i];
        if (s == State::Done) {
            p.setPen(Qt::NoPen);
            p.setBrush(prim);
        } else if (s == State::Current) {
            p.setPen(QPen(prim, 2));
            p.setBrush(theme::panel());
        } else {
            p.setPen(QPen(bor, 2));
            p.setBrush(theme::panel());
        }
        p.drawEllipse(c, rad, rad);
        f.setBold(true);
        f.setPointSizeF(8.5);
        p.setFont(f);
        p.setPen(s == State::Done ? QColor(Qt::white) : s == State::Current ? prim : mut);
        p.drawText(QRectF(c.x() - rad, c.y() - rad, 2 * rad, 2 * rad), Qt::AlignCenter, QString::number(i + 1));
        f.setBold(s == State::Current);
        f.setPointSizeF(8.5);
        p.setFont(f);
        p.setPen(s == State::Pending ? mut : txt);
        p.drawText(QRectF(r.left() + 2, cy + rad + 4, r.width() - 4, height() - cy - rad - 4), Qt::AlignHCenter | Qt::AlignTop,
                   steps_[i]);
    }
}

void StepIndicator::mousePressEvent(QMouseEvent *e)
{
    for (int i = 0; i < count(); ++i)
        if (stepRect(i).contains(e->position())) {
            emit stepClicked(i);
            return;
        }
}

// ===========================================================================
// JobTimeline
// ===========================================================================
JobTimeline::JobTimeline(QWidget *parent) : QWidget(parent)
{
    setCursor(Qt::PointingHandCursor);
    setToolTip(QStringLiteral("Trabajo completo: un tramo por archivo. Clic para ir a ese punto."));
}

void JobTimeline::setSegments(const std::vector<Segment> &s)
{
    segs_ = s;
    update();
}

void JobTimeline::setPosition(int file, double seconds)
{
    // En la reproducción llega en cada fotograma. Se compara con la posición donde el
    // cabezal está dibujado (no con la anterior recibida): a velocidad normal cada fotograma
    // mueve menos de un píxel y, si no, el cabezal nunca avanzaría ni se borraría su rastro.
    const bool fileChanged = file != file_;
    file_ = file;
    t_ = seconds;
    if (fileChanged) {
        update();
        return;
    }
    const QRectF b = bar();
    const double after = b.left() + b.width() * fraction();
    if (std::abs(after - drawnX_) < 0.5)
        return;
    const int x0 = static_cast<int>(std::floor(std::min(drawnX_, after))) - 5;
    const int x1 = static_cast<int>(std::ceil(std::max(drawnX_, after))) + 5;
    update(QRect(x0, 0, x1 - x0, height()));
}

double JobTimeline::totalSeconds() const
{
    double t = 0;
    for (const auto &s : segs_)
        t += std::max(0.0, s.seconds);
    return t;
}

double JobTimeline::fraction() const
{
    const double total = totalSeconds();
    if (total <= 0 || file_ < 0)
        return 0;
    double before = 0;
    for (int i = 0; i < file_ && i < static_cast<int>(segs_.size()); ++i)
        before += std::max(0.0, segs_[i].seconds);
    return std::clamp((before + t_) / total, 0.0, 1.0);
}

QRectF JobTimeline::bar() const
{
    return QRectF(1, 16, width() - 2, 22);
}

void JobTimeline::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF b = bar();
    const double total = totalSeconds();
    QPainterPath clip;
    clip.addRoundedRect(b, 5, 5);
    p.fillPath(clip, theme::track());
    if (total <= 0 || segs_.empty()) {
        p.setPen(theme::muted());
        p.drawText(b, Qt::AlignCenter, QStringLiteral("Sin programa cargado"));
        drawnX_ = b.left();
        return;
    }
    const QColor prim = theme::primary();
    const QColor shades[] = {prim, prim.lighter(135), prim.darker(125), prim.lighter(165)};
    double x = b.left();
    p.save();
    p.setClipPath(clip);
    QFont f = font();
    f.setPointSizeF(8);
    p.setFont(f);
    for (size_t i = 0; i < segs_.size(); ++i) {
        const double w = b.width() * std::max(0.0, segs_[i].seconds) / total;
        const QRectF r(x, b.top(), w, b.height());
        const bool opColor = segs_[i].color.isValid();
        QColor c = opColor ? segs_[i].color : shades[i % 4];
        const bool done = static_cast<int>(i) < file_;
        const bool cur = static_cast<int>(i) == file_;
        if (!done && !cur)
            c.setAlphaF(opColor ? 0.6 : 0.55);
        p.fillRect(r, c);
        if (i > 0) {
            p.fillRect(QRectF(r.left(), r.top(), 2, r.height()), theme::panel());
        }
        if (w > 60) {
            p.setPen(opColor ? QColor(15, 27, 51) : QColor(Qt::white));
            p.drawText(r.adjusted(6, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft,
                       p.fontMetrics().elidedText(QStringLiteral("%1. %2").arg(i + 1).arg(segs_[i].label), Qt::ElideRight,
                                                  static_cast<int>(w - 10)));
        }
        x += w;
    }
    p.restore();
    // Marcas de cambio de herramienta / volteo, encima de la barra
    x = b.left();
    f.setPointSizeF(7.5);
    p.setFont(f);
    for (size_t i = 0; i < segs_.size(); ++i) {
        if (i > 0 && (segs_[i].toolChange || segs_[i].sideChange)) {
            p.setPen(QPen(theme::text(), 1.5));
            p.drawLine(QPointF(x, b.top() - 3), QPointF(x, b.bottom()));
            const QString t = segs_[i].sideChange ? QStringLiteral("Volteo") : QStringLiteral("Cambio");
            p.setPen(theme::muted());
            p.drawText(QRectF(x - 40, 0, 80, b.top() - 3), Qt::AlignHCenter | Qt::AlignBottom, t);
        }
        x += b.width() * std::max(0.0, segs_[i].seconds) / total;
    }
    // Cabezal
    const double hx = b.left() + b.width() * fraction();
    drawnX_ = hx;
    p.setPen(QPen(theme::panel(), 4));
    p.drawLine(QPointF(hx, b.top() - 2), QPointF(hx, b.bottom() + 2));
    p.setPen(QPen(theme::text(), 2));
    p.drawLine(QPointF(hx, b.top() - 2), QPointF(hx, b.bottom() + 2));
}

void JobTimeline::seekTo(double px)
{
    const QRectF b = bar();
    const double total = totalSeconds();
    if (total <= 0 || segs_.empty())
        return;
    double t = std::clamp((px - b.left()) / b.width(), 0.0, 1.0) * total;
    for (size_t i = 0; i < segs_.size(); ++i) {
        const double s = std::max(0.0, segs_[i].seconds);
        if (t <= s || i + 1 == segs_.size()) {
            emit seekRequested(static_cast<int>(i), std::min(t, s));
            return;
        }
        t -= s;
    }
}

void JobTimeline::mousePressEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton)
        seekTo(e->position().x());
}

void JobTimeline::mouseMoveEvent(QMouseEvent *e)
{
    if (e->buttons() & Qt::LeftButton)
        seekTo(e->position().x());
}

// ===========================================================================
// FloatingPanel
// ===========================================================================
FloatingPanel::FloatingPanel(const QString &title, const QString &iconName, bool detachable, QWidget *parent)
    : QFrame(parent), home_(parent)
{
    setObjectName(QStringLiteral("ventanaFlotante"));
    setAttribute(Qt::WA_StyledBackground, true);
    // Sin sombra (QGraphicsDropShadowEffect): obligaba a volver a pintar la ventana
    // entera en cada fotograma del visor que tiene debajo. El borde la separa igual.
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    header_ = new QWidget;
    header_->setObjectName(QStringLiteral("cabeceraFlotante"));
    header_->setAttribute(Qt::WA_StyledBackground, true);
    header_->setCursor(Qt::SizeAllCursor);
    header_->installEventFilter(this);
    auto *h = new QHBoxLayout(header_);
    h->setContentsMargins(10, 6, 6, 6);
    h->setSpacing(6);
    auto *grip = new QLabel;
    grip->setPixmap(icons::pixmap(QStringLiteral("grip"), 16, theme::muted()));
    icon_ = new QLabel;
    title_ = new QLabel;
    title_->setObjectName(QStringLiteral("tituloFlotante"));
    h->addWidget(grip);
    h->addWidget(icon_);
    h->addWidget(title_, 1);
    auto mk = [this, h](const QString &ic, const QString &tip) {
        auto *b = new QToolButton;
        b->setIcon(icons::icon(ic));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        b->setCursor(Qt::ArrowCursor);
        h->addWidget(b);
        return b;
    };
    pop_ = mk(QStringLiteral("pop"), QStringLiteral("Desacoplar en una ventana aparte"));
    pop_->setVisible(detachable);
    auto *close = mk(QStringLiteral("x"), QStringLiteral("Cerrar"));
    close->setObjectName(QStringLiteral("cerrarFlotante"));
    connect(pop_, &QToolButton::clicked, this, [this] { setDetached(!detached_); });
    connect(close, &QToolButton::clicked, this, [this] {
        hide();
        emit closed();
    });
    v->addWidget(header_);
    scroll_ = new QScrollArea;
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->viewport()->setObjectName(QStringLiteral("cuerpoFlotante"));
    v->addWidget(scroll_, 1);
    // Pie con «Aceptar» (oculto salvo que se pida con setAcceptButton): los cambios ya se
    // aplican al momento; el botón solo da una forma clara de terminar y cerrar la ventana.
    footer_ = new QWidget;
    footer_->setObjectName(QStringLiteral("pieFlotante"));
    auto *fh = new QHBoxLayout(footer_);
    fh->setContentsMargins(10, 6, 10, 8);
    fh->addStretch(1);
    accept_ = new QPushButton(icons::icon(QStringLiteral("check"), Qt::white), QStringLiteral("Aceptar"));
    accept_->setObjectName(QStringLiteral("aceptarFlotante"));
    accept_->setToolTip(QStringLiteral("Terminar y cerrar la ventana (los cambios ya están guardados en el proyecto)"));
    theme::setRole(accept_, theme::Role::Primary);
    fh->addWidget(accept_);
    footer_->hide();
    connect(accept_, &QPushButton::clicked, this, [this] {
        hide();
        emit closed();
    });
    v->addWidget(footer_);
    setTitle(title, iconName);
    if (parent)
        parent->installEventFilter(this);
}

void FloatingPanel::setAcceptButton(bool on)
{
    footer_->setVisible(on);
    fitToParent();
}

void FloatingPanel::setTitle(const QString &title, const QString &iconName)
{
    title_->setText(title);
    icon_->setVisible(!iconName.isEmpty());
    if (!iconName.isEmpty())
        icon_->setPixmap(icons::pixmap(iconName, 16));
    setWindowTitle(title);
}

QWidget *FloatingPanel::setContent(QWidget *w)
{
    QWidget *old = takeContent();
    content_ = w;
    if (w) {
        scroll_->setWidget(w);
        w->show();
        w->installEventFilter(this);
        keepContentHeight();
    }
    fitToParent();
    return old;
}

QWidget *FloatingPanel::takeContent()
{
    QWidget *w = content_;
    if (w) {
        w->removeEventFilter(this);
        w->setMinimumHeight(0);
        scroll_->takeWidget();
        w->setParent(nullptr);
    }
    content_ = nullptr;
    return w;
}

void FloatingPanel::fitToParent()
{
    if (detached_ || !parentWidget())
        return;
    const QSize avail = parentWidget()->size() - QSize(24, 24);
    const int w = std::min(std::max(width(), 300), std::max(260, avail.width()));
    const int footer = footer_ && !footer_->isHidden() ? footer_->sizeHint().height() : 0;
    int h = header_->sizeHint().height() + footer + (content_ ? content_->sizeHint().height() + 14 : 120);
    h = fillHeight_ ? std::max(160, avail.height() + 24 - 2 * margin_) : std::min(h, std::max(160, avail.height()));
    resize(w, h);
    if (anchored_) {
        placeCorner();
        return;
    }
    move(std::clamp(x(), 0, std::max(0, parentWidget()->width() - width())),
         std::clamp(y(), 0, std::max(0, parentWidget()->height() - height())));
}

void FloatingPanel::fitHeightToContent()
{
    if (detached_ || fillHeight_ || !content_ || !parentWidget() || !isVisible())
        return;
    const int avail = std::max(160, parentWidget()->height() - 24);
    const int footer = footer_ && !footer_->isHidden() ? footer_->sizeHint().height() : 0;
    const int want = std::min(avail, header_->sizeHint().height() + footer + content_->sizeHint().height() + 14);
    if (want == height())
        return;
    resize(width(), want);
    if (anchored_)
        placeCorner();
    else
        move(x(), std::clamp(y(), 0, std::max(0, parentWidget()->height() - height())));
}

void FloatingPanel::placeCorner()
{
    const int x = anchor_ == Qt::TopLeftCorner || anchor_ == Qt::BottomLeftCorner
                      ? margin_
                      : parentWidget()->width() - width() - margin_;
    const int y = anchor_ == Qt::TopLeftCorner || anchor_ == Qt::TopRightCorner
                      ? margin_
                      : parentWidget()->height() - height() - margin_;
    move(std::max(0, x), std::max(0, y));
}

void FloatingPanel::setFillHeight(bool on)
{
    fillHeight_ = on;
    fitToParent();
}

void FloatingPanel::placeAt(Qt::Corner corner, int margin)
{
    // Queda anclada a esa esquina hasta que el usuario la arrastre
    anchor_ = corner;
    margin_ = margin;
    anchored_ = true;
    fitToParent();
}

void FloatingPanel::setDetached(bool on)
{
    if (on == detached_ || !home_)
        return;
    detached_ = on;
    const bool vis = isVisible();
    if (on) {
        const QPoint g = mapToGlobal(QPoint(0, 0));
        setParent(home_->window(), Qt::Tool);
        move(g);
        pop_->setIcon(icons::icon(QStringLiteral("pin")));
        pop_->setToolTip(QStringLiteral("Volver a acoplar en la vista"));
    } else {
        setParent(home_);
        setWindowFlags(Qt::Widget);
        pop_->setIcon(icons::icon(QStringLiteral("pop")));
        pop_->setToolTip(QStringLiteral("Desacoplar en una ventana aparte"));
        placeAt(Qt::TopRightCorner);
    }
    if (vis)
        show();
    raise();
}

void FloatingPanel::showEvent(QShowEvent *e)
{
    keepContentHeight();
    QFrame::showEvent(e);
}

void FloatingPanel::keepContentHeight()
{
    // Con poco alto el contenido se desplaza en la ventana en vez de aplastar sus filas: su
    // mínimo es su alto natural (los botones compactos no tienen otro mínimo que el texto)
    if (!content_ || settingMin_)
        return;
    settingMin_ = true;
    content_->setMinimumHeight(0);
    content_->setMinimumHeight(content_->sizeHint().height());
    settingMin_ = false;
}

bool FloatingPanel::eventFilter(QObject *o, QEvent *e)
{
    if (o == content_ && e->type() == QEvent::LayoutRequest) {
        keepContentHeight();
        // Al mostrarse u ocultarse opciones (p. ej. al marcar una casilla) la ventana crece o
        // encoge con su contenido, sin tener que cerrarla y abrirla otra vez
        QTimer::singleShot(0, this, [this] { fitHeightToContent(); });
    }
    if (o == parentWidget() && e->type() == QEvent::Resize && !detached_) {
        fitToParent();
        return false;
    }
    if (o != header_ || detached_)
        return QFrame::eventFilter(o, e);
    switch (e->type()) {
    case QEvent::MouseButtonPress: {
        auto *me = static_cast<QMouseEvent *>(e);
        if (me->button() == Qt::LeftButton) {
            dragging_ = true;
            anchored_ = false;
            dragStart_ = me->globalPosition().toPoint();
            posStart_ = pos();
            raise();
            return true;
        }
        break;
    }
    case QEvent::MouseMove:
        if (dragging_) {
            auto *me = static_cast<QMouseEvent *>(e);
            QPoint p = posStart_ + (me->globalPosition().toPoint() - dragStart_);
            if (parentWidget())
                p = QPoint(std::clamp(p.x(), 0, std::max(0, parentWidget()->width() - width())),
                           std::clamp(p.y(), 0, std::max(0, parentWidget()->height() - 40)));
            move(p);
            return true;
        }
        break;
    case QEvent::MouseButtonRelease:
        dragging_ = false;
        break;
    default:
        break;
    }
    return QFrame::eventFilter(o, e);
}

// ===========================================================================
// GradientVeil
// ===========================================================================
GradientVeil::GradientVeil(QWidget *window) : QWidget(window)
{
    setObjectName(QStringLiteral("veloModo"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFocusPolicy(Qt::NoFocus);
    anim_ = new QPropertyAnimation(this, "progress", this);
    connect(anim_, &QPropertyAnimation::finished, this, [this] {
        if (!target_)
            hide();   // oculto no cuesta nada al repintar lo de debajo
    });
    window->installEventFilter(this);
    hide();
    relayout();
}

void GradientVeil::setColor(const QColor &c)
{
    color_ = c;
    update();
}

void GradientVeil::setCoverage(double fraction)
{
    coverage_ = std::clamp(fraction, 0.01, 1.0);
    relayout();
}

bool GradientVeil::isAnimating() const
{
    return anim_->state() == QAbstractAnimation::Running;
}

void GradientVeil::setShown(bool on, bool animated)
{
    target_ = on;
    anim_->stop();
    if (on) {
        relayout();
        show();
        raise();
    }
    const qreal end = on ? 1.0 : 0.0;
    if (!animated || !isVisible()) {
        setProgress(end);
        if (!on)
            hide();
        return;
    }
    anim_->setDuration(on ? kShowMs : kHideMs);
    anim_->setEasingCurve(on ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
    anim_->setStartValue(progress_);
    anim_->setEndValue(end);
    anim_->start();
}

void GradientVeil::setProgress(qreal p)
{
    progress_ = std::clamp(p, 0.0, 1.0);
    update();
}

void GradientVeil::relayout()
{
    if (QWidget *w = parentWidget())
        setGeometry(0, 0, w->width(), std::max(1, static_cast<int>(std::lround(w->height() * coverage_))));
}

bool GradientVeil::eventFilter(QObject *o, QEvent *e)
{
    if (o == parentWidget() && e->type() == QEvent::Resize)
        relayout();
    if (o == parentWidget() && e->type() == QEvent::ChildAdded && target_)
        raise();   // siempre por encima de lo que se añada después
    return QWidget::eventFilter(o, e);
}

void GradientVeil::paintEvent(QPaintEvent *)
{
    if (progress_ <= 0)
        return;
    QPainter p(this);
    // El degradado baja desde arriba (su largo crece) mientras gana intensidad
    const double reach = std::max(1.0, height() * progress_);
    QColor top = color_;
    top.setAlphaF(color_.alphaF() * progress_);
    QColor mid = top;
    mid.setAlphaF(top.alphaF() * 0.45);
    QColor end = color_;
    end.setAlpha(0);
    QLinearGradient g(0, 0, 0, reach);
    g.setColorAt(0.0, top);
    g.setColorAt(0.5, mid);
    g.setColorAt(1.0, end);
    p.fillRect(QRectF(0, 0, width(), reach), g);
}

} // namespace adza::app
