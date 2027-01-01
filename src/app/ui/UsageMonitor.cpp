// SPDX-License-Identifier: MIT
#include "UsageMonitor.h"

#include "services/UsageLog.h"

#include <QAbstractButton>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDockWidget>
#include <QFormLayout>
#include <QGroupBox>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMainWindow>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QScrollBar>
#include <QShortcutEvent>
#include <QTabBar>
#include <QTabWidget>
#include <QTextDocument>
#include <QRegularExpression>
#include <QTimer>

namespace adza::app {

namespace {

const char *kHooked = "_adzaUso";
const char *kValueAtFocus = "_adzaUsoValor";

QString className(const QObject *o)
{
    QString c = QString::fromLatin1(o->metaObject()->className());
    const int i = c.lastIndexOf(QLatin1String("::"));
    return i >= 0 ? c.mid(i + 2) : c;
}

QString plain(const QString &s)
{
    if (!Qt::mightBeRichText(s))
        return s.simplified();
    QTextDocument d;
    d.setHtml(s);
    return d.toPlainText().simplified();
}

/// Etiqueta de un campo en un formulario («Profundidad:» junto a su casilla).
QString formLabel(const QWidget *w)
{
    const QWidget *p = w->parentWidget();
    if (!p)
        return {};
    for (auto *form : p->findChildren<QFormLayout *>()) {
        if (auto *lbl = qobject_cast<QLabel *>(form->labelForField(const_cast<QWidget *>(w))))
            return UsageMonitor::cleanText(plain(lbl->text())).remove(QLatin1Char(':'));
    }
    return {};
}

/// Nombre con el que se identifica un campo (lista, número, texto).
QString controlName(const QWidget *w)
{
    QString s = formLabel(w);
    if (s.isEmpty() && !w->objectName().isEmpty() && !w->objectName().startsWith(QLatin1String("qt_")))
        s = w->objectName();
    if (s.isEmpty())
        s = w->accessibleName();
    if (s.isEmpty())
        s = plain(w->toolTip()).left(80);
    if (s.isEmpty())
        s = className(w);
    return s;
}

bool isViewer(const QWidget *w)
{
    static const QStringList known = {QStringLiteral("PcbViewer"),   QStringLiteral("PcbViewer3D"),
                                      QStringLiteral("SimulationView"), QStringLiteral("ViewCube"),
                                      QStringLiteral("FiducialEditor"), QStringLiteral("CenterFrameTool")};
    const QString c = className(w);
    return known.contains(c) || c.contains(QLatin1String("View")) || c.contains(QLatin1String("Map")) ||
           c.contains(QLatin1String("Plot")) || w->inherits("QOpenGLWidget");
}

QWidget *viewerFor(QObject *obj)
{
    auto *w = qobject_cast<QWidget *>(obj);
    for (int depth = 0; w && depth < 3; ++depth, w = w->parentWidget())
        if (isViewer(w))
            return w;
    return nullptr;
}

QString widgetValue(const QWidget *w)
{
    if (auto *sb = qobject_cast<const QAbstractSpinBox *>(w))
        return sb->text();
    if (auto *le = qobject_cast<const QLineEdit *>(w))
        return le->echoMode() == QLineEdit::Normal ? le->text().left(80) : QString();
    return {};
}

bool isTrackedWindow(const QWidget *w)
{
    if (!w->isWindow() || qobject_cast<const QMenu *>(w) || qobject_cast<const QMainWindow *>(w))
        return false;
    const Qt::WindowType t = w->windowType();
    return t != Qt::Popup && t != Qt::ToolTip && t != Qt::SplashScreen && t != Qt::Desktop;
}

} // namespace

UsageMonitor::UsageMonitor(QObject *parent) : QObject(parent), viewTimer_(new QTimer(this))
{
    clock_.start();
    viewTimer_->setSingleShot(true);
    viewTimer_->setInterval(1500);
    connect(viewTimer_, &QTimer::timeout, this, &UsageMonitor::flushView);
    qApp->installEventFilter(this);
}

UsageMonitor::~UsageMonitor()
{
    flushView();
    if (qApp)
        qApp->removeEventFilter(this);
}

QString UsageMonitor::cleanText(QString s)
{
    s.remove(QRegularExpression(QStringLiteral("&(?!&)")));
    s.replace(QStringLiteral("&&"), QStringLiteral("&"));
    s.remove(QChar(0x2026));
    s.remove(QStringLiteral("..."));
    return s.simplified();
}

QJsonObject UsageMonitor::describe(const QWidget *w)
{
    QJsonObject o;
    if (!w)
        return o;
    o.insert(QStringLiteral("clase"), className(w));
    if (!w->objectName().isEmpty() && !w->objectName().startsWith(QLatin1String("qt_")))
        o.insert(QStringLiteral("obj"), w->objectName());
    QString text;
    if (auto *b = qobject_cast<const QAbstractButton *>(w))
        text = cleanText(b->text());
    if (!text.isEmpty())
        o.insert(QStringLiteral("texto"), text);
    else {
        const QString tip = plain(w->toolTip());
        if (!tip.isEmpty())
            o.insert(QStringLiteral("tip"), tip.left(100));
    }
    // Ubicación: grupos, paneles, pestañas y ventana que lo contienen (de fuera hacia dentro)
    QStringList path;
    for (const QWidget *p = w->parentWidget(); p && path.size() < 6; p = p->parentWidget()) {
        QString part;
        if (auto *g = qobject_cast<const QGroupBox *>(p))
            part = cleanText(g->title());
        else if (auto *d = qobject_cast<const QDockWidget *>(p))
            part = d->windowTitle();
        else if (auto *tw = qobject_cast<const QTabWidget *>(p)) {
            for (int i = 0; i < tw->count(); ++i)
                if (tw->widget(i) && tw->widget(i)->isAncestorOf(w))
                    part = cleanText(tw->tabText(i));
        } else if (p->isWindow() && !qobject_cast<const QMainWindow *>(p))
            part = p->windowTitle();
        else if (!p->objectName().isEmpty() && !p->objectName().startsWith(QLatin1String("qt_")))
            part = p->objectName();
        if (!part.isEmpty() && (path.isEmpty() || path.first() != part))
            path.prepend(part);
        if (p->isWindow())
            break;
    }
    if (!path.isEmpty())
        o.insert(QStringLiteral("ruta"), path.join(QStringLiteral(" › ")));
    return o;
}

void UsageMonitor::hook(QWidget *w)
{
    if (w->property(kHooked).toBool())
        return;
    w->setProperty(kHooked, true);

    if (auto *b = qobject_cast<QAbstractButton *>(w)) {
        connect(b, &QAbstractButton::clicked, this, [b](bool checked) {
            QJsonObject o = describe(b);
            if (b->isCheckable())
                o.insert(QStringLiteral("activo"), checked);
            usage(QStringLiteral("clic"), o);
        });
    } else if (auto *cb = qobject_cast<QComboBox *>(w)) {
        connect(cb, &QComboBox::activated, this, [cb](int i) {
            QJsonObject o = describe(cb);
            o.remove(QStringLiteral("tip"));
            o.insert(QStringLiteral("control"), controlName(cb));
            o.insert(QStringLiteral("texto"), cleanText(cb->itemText(i)));
            usage(QStringLiteral("eleccion"), o);
        });
    } else if (auto *tb = qobject_cast<QTabBar *>(w)) {
        connect(tb, &QTabBar::tabBarClicked, this, [tb](int i) {
            if (i < 0 || i == tb->currentIndex())
                return;
            QJsonObject o = describe(tb->parentWidget() ? tb->parentWidget() : tb);
            o.remove(QStringLiteral("tip"));
            o.insert(QStringLiteral("texto"), cleanText(tb->tabText(i)));
            usage(QStringLiteral("pestana_interna"), o);
        });
    } else if (auto *sb = qobject_cast<QAbstractSpinBox *>(w)) {
        connect(sb, &QAbstractSpinBox::editingFinished, this, [sb] {
            const QString v = widgetValue(sb);
            if (v == sb->property(kValueAtFocus).toString())
                return;
            sb->setProperty(kValueAtFocus, v);
            QJsonObject o = describe(sb);
            o.remove(QStringLiteral("tip"));
            o.insert(QStringLiteral("control"), controlName(sb));
            o.insert(QStringLiteral("texto"), v);
            usage(QStringLiteral("edicion"), o);
        });
    } else if (auto *le = qobject_cast<QLineEdit *>(w)) {
        // Los campos de texto internos de listas y casillas numéricas no se anotan aparte
        if (qobject_cast<QAbstractSpinBox *>(le->parentWidget()) || qobject_cast<QComboBox *>(le->parentWidget()))
            return;
        connect(le, &QLineEdit::editingFinished, this, [le] {
            const QString v = widgetValue(le);
            if (v == le->property(kValueAtFocus).toString())
                return;
            le->setProperty(kValueAtFocus, v);
            QJsonObject o = describe(le);
            o.remove(QStringLiteral("tip"));
            o.insert(QStringLiteral("control"), controlName(le));
            o.insert(QStringLiteral("texto"), v);
            usage(QStringLiteral("edicion"), o);
        });
    } else if (auto *sl = qobject_cast<QAbstractSlider *>(w); sl && !qobject_cast<QScrollBar *>(w)) {
        connect(sl, &QAbstractSlider::sliderReleased, this, [sl] {
            QJsonObject o = describe(sl);
            o.remove(QStringLiteral("tip"));
            o.insert(QStringLiteral("control"), controlName(sl));
            o.insert(QStringLiteral("texto"), QString::number(sl->value()));
            usage(QStringLiteral("edicion"), o);
        });
    } else if (auto *m = qobject_cast<QMenu *>(w)) {
        connect(m, &QMenu::triggered, this, [this, m](QAction *a) {
            if (!a || a->menu())
                return;
            const qint64 now = clock_.elapsed();
            // Una opción de submenú llega también a cada menú padre; un atajo ya se anotó
            if (a == lastMenuAction_ && now - lastMenuAt_ < 300)
                return;
            lastMenuAction_ = a;
            lastMenuAt_ = now;
            QJsonObject o{{QStringLiteral("texto"), cleanText(a->text())}};
            if (!a->objectName().isEmpty())
                o.insert(QStringLiteral("obj"), a->objectName());
            if (!m->title().isEmpty())
                o.insert(QStringLiteral("menu"), cleanText(m->title()));
            else if (auto *owner = m->parentWidget(); owner && owner != m->window())
                o.insert(QStringLiteral("menu"), controlName(owner));
            if (a->isCheckable())
                o.insert(QStringLiteral("activo"), a->isChecked());
            usage(QStringLiteral("menu"), o);
        });
    }
}

void UsageMonitor::onWindowShown(QWidget *w)
{
    if (windowSince_.contains(w))
        return;
    windowSince_.insert(w, clock_.elapsed());
    // Sin Qt::UniqueConnection: con una lambda Qt no puede comprobarla y escribía un aviso
    // («unique connections require a pointer to member function») cada vez que se abría una ventana.
    // Quitar la entrada dos veces no hace daño.
    connect(w, &QObject::destroyed, this, [this, w] { windowSince_.remove(w); });
    QJsonObject o{{QStringLiteral("titulo"), w->windowTitle().isEmpty() ? className(w) : w->windowTitle()},
                  {QStringLiteral("clase"), className(w)}};
    if (!w->objectName().isEmpty() && !w->objectName().startsWith(QLatin1String("qt_")))
        o.insert(QStringLiteral("obj"), w->objectName());
    if (auto *mb = qobject_cast<QMessageBox *>(w))
        o.insert(QStringLiteral("texto"), plain(mb->text()).left(240));
    usage(QStringLiteral("ventana_abre"), o);
}

void UsageMonitor::onWindowHidden(QWidget *w)
{
    auto it = windowSince_.find(w);
    if (it == windowSince_.end())
        return;
    const qint64 since = it.value();
    windowSince_.erase(it);
    QJsonObject o{{QStringLiteral("titulo"), w->windowTitle().isEmpty() ? className(w) : w->windowTitle()},
                  {QStringLiteral("clase"), className(w)},
                  {QStringLiteral("duracion_ms"), clock_.elapsed() - since}};
    if (auto *mb = qobject_cast<QMessageBox *>(w)) {
        if (auto *b = mb->clickedButton())
            o.insert(QStringLiteral("boton"), cleanText(b->text()));
    } else if (auto *d = qobject_cast<QDialog *>(w)) {
        o.insert(QStringLiteral("resultado"), d->result() == QDialog::Accepted ? QStringLiteral("aceptada")
                                                                                : QStringLiteral("cancelada"));
    }
    usage(QStringLiteral("ventana_cierra"), o);
}

void UsageMonitor::noteViewInteraction(QWidget *viewer, bool wheel)
{
    if (viewWidget_ && viewWidget_ != viewer)
        flushView();
    if (!viewWidget_) {
        viewWidget_ = viewer;
        viewStart_ = clock_.elapsed();
    }
    (wheel ? viewWheel_ : viewDrags_)++;
    viewTimer_->start();
}

void UsageMonitor::flushView()
{
    if (viewWidget_ && (viewWheel_ || viewDrags_)) {
        QJsonObject o{{QStringLiteral("widget"), className(viewWidget_)},
                      {QStringLiteral("rueda"), viewWheel_},
                      {QStringLiteral("pulsaciones"), viewDrags_},
                      {QStringLiteral("duracion_ms"), clock_.elapsed() - viewStart_}};
        if (!viewWidget_->objectName().isEmpty())
            o.insert(QStringLiteral("obj"), viewWidget_->objectName());
        usage(QStringLiteral("vista"), o);
    }
    viewWidget_ = nullptr;
    viewWheel_ = viewDrags_ = 0;
}

void UsageMonitor::noteInput()
{
    const qint64 now = clock_.elapsed();
    if (lastInput_ > 0 && now - lastInput_ > kIdleSeconds * 1000)
        usage(QStringLiteral("inactivo"), {{QStringLiteral("segundos"), (now - lastInput_) / 1000}});
    lastInput_ = now;
}

bool UsageMonitor::eventFilter(QObject *obj, QEvent *ev)
{
    switch (ev->type()) {
    case QEvent::Show:
        if (obj->isWidgetType()) {
            auto *w = static_cast<QWidget *>(obj);
            hook(w);
            if (isTrackedWindow(w))
                onWindowShown(w);
        }
        break;
    case QEvent::Hide:
        if (obj->isWidgetType() && static_cast<QWidget *>(obj)->isWindow())
            onWindowHidden(static_cast<QWidget *>(obj));
        break;
    case QEvent::FocusIn:
        if (qobject_cast<QAbstractSpinBox *>(obj) || qobject_cast<QLineEdit *>(obj))
            obj->setProperty(kValueAtFocus, widgetValue(static_cast<QWidget *>(obj)));
        break;
    case QEvent::Shortcut: {
        auto *se = static_cast<QShortcutEvent *>(ev);
        QJsonObject o;
        if (auto *a = qobject_cast<QAction *>(obj)) {
            o.insert(QStringLiteral("texto"), cleanText(a->text()));
            if (!a->objectName().isEmpty())
                o.insert(QStringLiteral("obj"), a->objectName());
            lastMenuAction_ = a; // el menú que la contiene también avisará: no repetir
            lastMenuAt_ = clock_.elapsed();
        } else if (obj->isWidgetType()) {
            o = describe(static_cast<QWidget *>(obj));
        }
        o.insert(QStringLiteral("teclas"), se->key().toString(QKeySequence::PortableText));
        usage(QStringLiteral("atajo"), o);
        break;
    }
    case QEvent::KeyPress:
        noteInput();
        break;
    case QEvent::MouseButtonPress:
    case QEvent::Wheel:
        if (obj->isWidgetType()) {
            noteInput();
            if (QWidget *v = viewerFor(obj))
                noteViewInteraction(v, ev->type() == QEvent::Wheel);
        }
        break;
    case QEvent::ApplicationStateChange:
        if (obj == qApp) {
            const auto st = QGuiApplication::applicationState();
            if (st == Qt::ApplicationActive || st == Qt::ApplicationInactive)
                usage(QStringLiteral("app_estado"), {{QStringLiteral("activa"), st == Qt::ApplicationActive}});
        }
        break;
    default:
        break;
    }
    return QObject::eventFilter(obj, ev);
}

} // namespace adza::app
