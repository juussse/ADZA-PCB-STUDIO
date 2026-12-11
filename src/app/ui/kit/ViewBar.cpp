// SPDX-License-Identifier: MIT
#include "ViewBar.h"

#include "ui/Icons.h"

#include <QAction>
#include <QButtonGroup>
#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>

namespace adza::app {

ViewBar::ViewBar(bool with3d, QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("barraVista"));
    setAttribute(Qt::WA_StyledBackground, true);
    lay_ = new QHBoxLayout(this);
    lay_->setContentsMargins(8, 4, 12, 4);
    lay_->setSpacing(4);

    // Cara vista: botones de icono exclusivos, pegados (segmentado)
    auto *seg = new QWidget(this);
    seg->setObjectName(QStringLiteral("segmentoVista"));
    seg->setAttribute(Qt::WA_StyledBackground, true);
    auto *sl = new QHBoxLayout(seg);
    sl->setContentsMargins(0, 0, 0, 0);
    sl->setSpacing(0);
    auto *group = new QButtonGroup(this);
    group->setExclusive(true);
    const struct { const char *id, *icon, *tip; } defs[] = {
        {"vistaSuperior", "vista_sup", "Cara superior"},
        {"vistaInferior", "vista_inf", "Cara inferior (espejada)"},
        {"vista3d", "cube", "3D"},
    };
    for (int i = 0; i < (with3d ? 3 : 2); ++i) {
        auto *b = new QToolButton(seg);
        b->setObjectName(QString::fromLatin1(defs[i].id));
        b->setProperty("botonVista", true);
        b->setCheckable(true);
        b->setAutoRaise(true);
        b->setIcon(icons::icon(QString::fromLatin1(defs[i].icon)));
        b->setIconSize(QSize(20, 20));
        b->setToolTip(QString::fromUtf8(defs[i].tip));
        b->setAccessibleName(QString::fromUtf8(defs[i].tip));
        group->addButton(b, i);
        sl->addWidget(b);
        views_[i] = b;
    }
    views_[Top]->setChecked(true);
    connect(group, &QButtonGroup::idClicked, this, [this](int id) {
        if (id == view_)
            return;
        view_ = id;
        emit viewRequested(id);
    });
    lay_->addWidget(seg);

    tools_ = new QHBoxLayout;
    tools_->setContentsMargins(0, 0, 0, 0);
    tools_->setSpacing(2);
    auto *sep = new QFrame(this);
    sep->setObjectName(QStringLiteral("separadorVista"));
    sep->setFrameShape(QFrame::VLine);
    sep->setFixedWidth(9);
    lay_->addWidget(sep);
    lay_->addLayout(tools_);
    lay_->addStretch(1);

    coords_ = new QLabel(this);
    coords_->setObjectName(QStringLiteral("coordenadasVista"));
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    coords_->setFont(mono);
    clearCoordinates();
    lay_->addWidget(coords_);
}

void ViewBar::setView(int v)
{
    if (v < 0 || v > 2 || !views_[v])
        return;
    view_ = v;
    views_[v]->setChecked(true);
}

void ViewBar::setViewTip(int v, const QString &tip)
{
    if (v >= 0 && v <= 2 && views_[v])
        views_[v]->setToolTip(tip);
}

QToolButton *ViewBar::viewButton(int v) const
{
    return v >= 0 && v <= 2 ? views_[v] : nullptr;
}

QToolButton *ViewBar::addTool(QAction *a)
{
    auto *b = new QToolButton(this);
    b->setDefaultAction(a);
    b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    b->setAutoRaise(true);
    b->setIconSize(QSize(18, 18));
    b->setProperty("herramientaVista", true);
    if (!a->objectName().isEmpty())
        b->setObjectName(QStringLiteral("vista_") + a->objectName());
    tools_->addWidget(b);
    return b;
}

void ViewBar::addSeparator()
{
    auto *s = new QFrame(this);
    s->setObjectName(QStringLiteral("separadorVista"));
    s->setFrameShape(QFrame::VLine);
    s->setFixedWidth(9);
    tools_->addWidget(s);
}

QMenu *ViewBar::moreMenu()
{
    if (!more_) {
        more_ = new QToolButton(this);
        more_->setObjectName(QStringLiteral("masVista"));
        more_->setText(QStringLiteral("⋯"));
        more_->setToolTip(QStringLiteral("Más opciones de la vista"));
        more_->setPopupMode(QToolButton::InstantPopup);
        more_->setAutoRaise(true);
        more_->setMenu(new QMenu(more_));
        tools_->addWidget(more_);
    }
    return more_->menu();
}

void ViewBar::setCoordinates(const QPointF &w)
{
    coords_->setText(QStringLiteral("X %1   Y %2").arg(w.x(), 0, 'f', 2).arg(w.y(), 0, 'f', 2));
}

void ViewBar::clearCoordinates()
{
    coords_->setText(QStringLiteral("X —   Y —"));
}

void ViewBar::floatOver(QWidget *host, int bottomMargin)
{
    host_ = host;
    bottomMargin_ = bottomMargin;
    setParent(host);
    setProperty("flotante", true);
    if (coords_)
        coords_->hide();
    lay_->setContentsMargins(4, 3, 4, 3);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    host->installEventFilter(this);
    placeOverHost();
    show();
    raise();
}

void ViewBar::placeOverHost()
{
    if (!host_)
        return;
    adjustSize();
    move((host_->width() - width()) / 2, host_->height() - height() - bottomMargin_);
}

bool ViewBar::eventFilter(QObject *o, QEvent *e)
{
    if (o == host_ && (e->type() == QEvent::Resize || e->type() == QEvent::Show)) {
        placeOverHost();
        raise();
    }
    return QWidget::eventFilter(o, e);
}

} // namespace adza::app
