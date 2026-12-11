// SPDX-License-Identifier: MIT
#include "MessagesPanel.h"
#include "services/UsageLog.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

namespace {
QString severityText(Severity s)
{
    switch (s) {
    case Severity::Error: return QStringLiteral("Error");
    case Severity::Warning: return QStringLiteral("Aviso");
    case Severity::Info: return QStringLiteral("Info");
    }
    return {};
}
QColor severityColor(Severity s)
{
    switch (s) {
    case Severity::Error: return QColor(192, 57, 43);
    case Severity::Warning: return QColor(185, 119, 14);
    case Severity::Info: return QColor(110, 110, 110);
    }
    return {};
}
} // namespace

MessagesPanel::MessagesPanel(QWidget *parent) : QWidget(parent)
{
    auto *lay = new QVBoxLayout(this);
    lay->setContentsMargins(4, 4, 4, 4);
    auto *bar = new QHBoxLayout;
    filter_ = new QComboBox;
    filter_->addItems({QStringLiteral("Todos"), QStringLiteral("Avisos y errores"), QStringLiteral("Solo errores")});
    filter_->setCurrentIndex(1);
    summary_ = new QLabel;
    auto *clearBtn = new QPushButton(QStringLiteral("Limpiar"));
    bar->addWidget(new QLabel(QStringLiteral("Mostrar:")));
    bar->addWidget(filter_);
    bar->addWidget(summary_, 1);
    bar->addWidget(clearBtn);
    lay->addLayout(bar);

    tree_ = new QTreeWidget;
    tree_->setHeaderLabels({QStringLiteral("Tipo"), QStringLiteral("Archivo"), QStringLiteral("Línea"),
                            QStringLiteral("Mensaje")});
    tree_->setRootIsDecorated(false);
    tree_->setUniformRowHeights(true);
    tree_->setAlternatingRowColors(true);
    tree_->header()->setSectionResizeMode(3, QHeaderView::Stretch);
    tree_->setColumnWidth(0, 60);
    tree_->setColumnWidth(1, 220);
    tree_->setColumnWidth(2, 50);
    lay->addWidget(tree_);

    connect(filter_, &QComboBox::currentIndexChanged, this, &MessagesPanel::applyFilter);
    connect(clearBtn, &QPushButton::clicked, this, &MessagesPanel::clear);
}

void MessagesPanel::addMessages(const QList<ImportMessage> &msgs)
{
    // Registro de uso: errores y avisos que ve el usuario
    for (const auto &m : msgs)
        if (m.severity != Severity::Info)
            usage(m.severity == Severity::Error ? QStringLiteral("error") : QStringLiteral("aviso"),
                  {{QStringLiteral("origen"), QStringLiteral("mensajes")},
                   {QStringLiteral("titulo"), m.file},
                   {QStringLiteral("texto"), m.text.left(400)}});
    for (const auto &m : msgs) {
        auto *it = new QTreeWidgetItem(tree_);
        it->setText(0, severityText(m.severity));
        it->setForeground(0, severityColor(m.severity));
        it->setData(0, Qt::UserRole, static_cast<int>(m.severity));
        it->setText(1, m.file);
        it->setText(2, m.line > 0 ? QString::number(m.line) : QString());
        it->setText(3, m.text);
        it->setToolTip(3, m.text);
        if (m.severity == Severity::Error)
            ++errors_;
        else if (m.severity == Severity::Warning)
            ++warnings_;
    }
    applyFilter();
    emit countsChanged(errors_, warnings_);
    emit added(msgs);
}

void MessagesPanel::addMessage(Severity s, const QString &file, const QString &text)
{
    addMessages({ImportMessage{s, file, 0, text}});
}

void MessagesPanel::clear()
{
    tree_->clear();
    errors_ = warnings_ = 0;
    applyFilter();
    emit countsChanged(0, 0);
}

void MessagesPanel::applyFilter()
{
    const int f = filter_->currentIndex();
    for (int i = 0; i < tree_->topLevelItemCount(); ++i) {
        auto *it = tree_->topLevelItem(i);
        const auto s = static_cast<Severity>(it->data(0, Qt::UserRole).toInt());
        const bool show = f == 0 || (f == 1 && s != Severity::Info) || (f == 2 && s == Severity::Error);
        it->setHidden(!show);
    }
    summary_->setText(QStringLiteral("  %1 errores · %2 avisos").arg(errors_).arg(warnings_));
}

} // namespace adza::app
