// SPDX-License-Identifier: MIT
#include "Ribbon.h"

#include "CommandRegistry.h"

#include <QAction>
#include <QButtonGroup>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QPushButton>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace adza::app {

Ribbon::Ribbon(CommandRegistry *commands, QWidget *parent)
    : QWidget(parent), commands_(commands), groups_(new QStackedWidget), tabGroup_(new QButtonGroup(this))
{
    setObjectName(QStringLiteral("cinta"));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto *app = new QWidget;
    app->setObjectName(QStringLiteral("barraAplicacion"));
    appBar_ = new QHBoxLayout(app);
    appBar_->setContentsMargins(6, 3, 8, 3);
    appBar_->setSpacing(2);
    v->addWidget(app);

    auto *tabs = new QWidget;
    tabs->setObjectName(QStringLiteral("filaPestanas"));
    tabRow_ = new QHBoxLayout(tabs);
    tabRow_->setContentsMargins(6, 0, 6, 0);
    tabRow_->setSpacing(2);
    tabLead_ = new QHBoxLayout;
    tabLead_->setContentsMargins(0, 0, 10, 0);
    tabRow_->addLayout(tabLead_);
    tabRow_->addStretch(1);
    // Como en A1: una columna a la izquierda que ocupa las pestañas y los grupos (selector de modo)
    auto *body = new QWidget;
    body->setObjectName(QStringLiteral("cuerpoCinta"));
    auto *bh = new QHBoxLayout(body);
    bh->setContentsMargins(0, 0, 0, 0);
    bh->setSpacing(0);
    auto *lead = new QWidget;
    lead->setObjectName(QStringLiteral("columnaCinta"));
    lead->setAttribute(Qt::WA_StyledBackground, true);
    leadColumn_ = new QVBoxLayout(lead);
    leadColumn_->setContentsMargins(8, 6, 6, 6);
    leadColumn_->setSpacing(0);
    bh->addWidget(lead);
    auto *right = new QVBoxLayout;
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    right->addWidget(tabs);
    groups_->setObjectName(QStringLiteral("filaGrupos"));
    right->addWidget(groups_);
    bh->addLayout(right, 1);
    v->addWidget(body);
    tabGroup_->setExclusive(true);
    connect(tabGroup_, &QButtonGroup::idClicked, this, [this](int i) {
        setCurrentTab(i);
        emit tabClicked(i);
    });
}

QPushButton *Ribbon::addTab(const QString &key, const QString &title)
{
    auto *b = new QPushButton(title);
    b->setProperty("pestanaCinta", true);
    b->setCheckable(true);
    b->setCursor(Qt::PointingHandCursor);
    QFont f = b->font();
    f.setCapitalization(QFont::AllUppercase);
    f.setPointSizeF(f.pointSizeF() * 0.92);
    f.setLetterSpacing(QFont::PercentageSpacing, 104);
    b->setFont(f);
    tabGroup_->addButton(b, static_cast<int>(tabs_.size()));
    tabRow_->insertWidget(tabRow_->count() - 1, b);   // antes del estiramiento
    tabs_ << b;
    tabKeys_ << key;

    auto *page = new QWidget;
    page->setObjectName(QStringLiteral("grupos_") + key);
    auto *row = new QHBoxLayout(page);
    row->setContentsMargins(8, 4, 8, 2);
    row->setSpacing(4);
    row->addStretch(1);
    groups_->addWidget(page);
    groupRows_.insert(key, row);
    if (tabs_.size() == 1)
        b->setChecked(true);
    return b;
}

QWidget *Ribbon::addGroup(const QString &tabKey, const QString &name, const QStringList &big, const QStringList &menuIds)
{
    QHBoxLayout *row = groupRows_.value(tabKey);
    if (!row)
        return nullptr;
    // Separador entre grupos
    QFrame *sep = nullptr;
    if (row->count() > 1) {
        sep = new QFrame;
        sep->setObjectName(QStringLiteral("separadorGrupo"));
        sep->setFrameShape(QFrame::VLine);
        sep->setFixedWidth(1);
        row->insertWidget(row->count() - 1, sep);
    }
    auto *g = new QWidget;
    g->setObjectName(QStringLiteral("grupoCinta"));
    auto *gv = new QVBoxLayout(g);
    gv->setContentsMargins(2, 0, 2, 0);
    gv->setSpacing(0);
    auto *icons = new QHBoxLayout;
    icons->setSpacing(2);
    for (const QString &id : big) {
        QAction *a = commands_->action(id);
        if (!a)
            continue;
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("cinta_") + id);
        b->setProperty("botonCinta", true);
        b->setDefaultAction(a);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(28, 28));
        b->setAutoRaise(true);
        icons->addWidget(b);
        commandButtons_.insert(id, b);
        // Un comando oculto (p. ej. de otro modo de trabajo) no deja hueco en la cinta
        b->setVisible(a->isVisible());
        connect(a, &QAction::changed, b, [a, b] { b->setVisible(a->isVisible()); });
    }
    gv->addLayout(icons);
    auto *label = new QToolButton;
    label->setObjectName(QStringLiteral("nombreGrupo"));
    label->setText(name + QStringLiteral(" ▾"));
    label->setAutoRaise(true);
    label->setPopupMode(QToolButton::InstantPopup);
    label->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *menu = new QMenu(label);
    menu->setTitle(name);
    for (const QString &id : menuIds.isEmpty() ? big : menuIds)
        if (QAction *a = commands_->action(id))
            menu->addAction(a);
    label->setMenu(menu);
    gv->addWidget(label, 0, Qt::AlignHCenter);
    row->insertWidget(row->count() - 1, g);
    groupButtons_.insert(tabKey + QLatin1Char('/') + name, label);
    // Un grupo sin ningún botón visible (todos de otro modo de trabajo) no se muestra
    QList<QAction *> bigActions;
    for (const QString &id : big)
        if (QAction *a = commands_->action(id))
            bigActions << a;
    if (!bigActions.isEmpty()) {
        auto refresh = [g, sep, bigActions] {
            bool any = false;
            for (auto *a : bigActions)
                any = any || a->isVisible();
            g->setVisible(any);
            if (sep)
                sep->setVisible(any);
        };
        refresh();
        for (auto *a : bigActions)
            connect(a, &QAction::changed, g, refresh);
    }
    return g;
}

void Ribbon::setCurrentTab(int index)
{
    if (index < 0 || index >= tabs_.size())
        return;
    tabs_[index]->setChecked(true);
    groups_->setCurrentIndex(index);
}

int Ribbon::currentTab() const
{
    return groups_->currentIndex();
}

QToolButton *Ribbon::commandButton(const QString &id) const
{
    return commandButtons_.value(id);
}

QToolButton *Ribbon::groupButton(const QString &tabKey, const QString &name) const
{
    return groupButtons_.value(tabKey + QLatin1Char('/') + name);
}

} // namespace adza::app
