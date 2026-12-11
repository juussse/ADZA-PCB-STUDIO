// SPDX-License-Identifier: MIT
#include "ShortcutsDialog.h"

#include "CommandRegistry.h"
#include "ui/Icons.h"

#include <QAction>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace adza::app {

namespace {
QString groupLabel(const CommandSpec &s)
{
    QString tab = s.tab;
    if (!tab.isEmpty())
        tab[0] = tab[0].toUpper();
    return s.group.isEmpty() ? tab : tab + QStringLiteral(" · ") + s.group.left(1) + s.group.mid(1).toLower();
}
} // namespace

ShortcutsDialog::ShortcutsDialog(CommandRegistry *registry, QWidget *parent) : QDialog(parent), reg_(registry)
{
    setObjectName(QStringLiteral("dialogoAtajos"));
    setWindowTitle(QStringLiteral("Atajos de teclado"));
    resize(640, 560);
    auto *v = new QVBoxLayout(this);
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("buscarAtajo"));
    search_->setPlaceholderText(QStringLiteral("Buscar comando o atajo"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    v->addWidget(search_);
    table_ = new QTableWidget(0, 4);
    table_->setObjectName(QStringLiteral("tablaAtajos"));
    table_->setHorizontalHeaderLabels({QStringLiteral("Comando"), QStringLiteral("Dónde"), QStringLiteral("Atajo"), QString()});
    table_->verticalHeader()->hide();
    table_->setSelectionMode(QAbstractItemView::NoSelection);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Fixed);
    table_->setColumnWidth(2, 150);
    table_->setColumnWidth(3, 34);
    v->addWidget(table_, 1);
    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("estadoAtajos"));
    status_->setWordWrap(true);
    v->addWidget(status_);
    auto *bb = new QDialogButtonBox;
    auto *closeBtn = bb->addButton(QStringLiteral("Cerrar"), QDialogButtonBox::RejectRole);
    closeBtn->setObjectName(QStringLiteral("cerrarAtajos"));
    auto *resetAll = bb->addButton(QStringLiteral("Restablecer todos"), QDialogButtonBox::ResetRole);
    resetAll->setObjectName(QStringLiteral("restablecerAtajos"));
    connect(resetAll, &QPushButton::clicked, this, [this] {
        for (const QString &id : reg_->ids())
            reg_->resetShortcut(id);
        rebuild();
    });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);
    connect(search_, &QLineEdit::textChanged, this, [this] { rebuild(); });
    rebuild();
}

int ShortcutsDialog::rowOf(const QString &id) const
{
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toString() == id)
            return r;
    return -1;
}

void ShortcutsDialog::rebuild()
{
    table_->setRowCount(0);
    const QString f = search_->text().trimmed();
    for (const QString &id : reg_->ids()) {
        const CommandSpec s = reg_->spec(id);
        const QString seq = reg_->shortcut(id).toString(QKeySequence::NativeText);
        if (!f.isEmpty() && !s.name.contains(f, Qt::CaseInsensitive) && !seq.contains(f, Qt::CaseInsensitive)
            && !id.contains(f, Qt::CaseInsensitive))
            continue;
        const int r = table_->rowCount();
        table_->insertRow(r);
        auto *name = new QTableWidgetItem(icons::icon(s.icon.isEmpty() ? QStringLiteral("dots") : s.icon), s.name);
        name->setData(Qt::UserRole, id);
        name->setFlags(Qt::ItemIsEnabled);
        name->setToolTip(s.tip);
        table_->setItem(r, 0, name);
        auto *where = new QTableWidgetItem(groupLabel(s));
        where->setFlags(Qt::ItemIsEnabled);
        table_->setItem(r, 1, where);
        auto *edit = new QKeySequenceEdit(reg_->shortcut(id));
        edit->setObjectName(QStringLiteral("atajo_") + id);
        if (auto *le = edit->findChild<QLineEdit *>())
            le->setPlaceholderText(QStringLiteral("Sin atajo"));
        connect(edit, &QKeySequenceEdit::editingFinished, this, [this, id, edit] {
            QKeySequence k = edit->keySequence();
            if (k.count() > 1)
                k = QKeySequence(k[0]);   // una sola combinación
            reg_->setShortcut(id, k);
            refreshConflicts();
        });
        table_->setCellWidget(r, 2, edit);
        auto *reset = new QToolButton;
        reset->setObjectName(QStringLiteral("restablecer_") + id);
        reset->setIcon(icons::icon(QStringLiteral("reset")));
        reset->setToolTip(QStringLiteral("Restablecer (%1)").arg(s.shortcut.isEmpty() ? QStringLiteral("sin atajo")
                                                                                      : s.shortcut.toString(QKeySequence::NativeText)));
        reset->setAutoRaise(true);
        connect(reset, &QToolButton::clicked, this, [this, id, edit] {
            reg_->resetShortcut(id);
            edit->setKeySequence(reg_->shortcut(id));
            refreshConflicts();
        });
        table_->setCellWidget(r, 3, reset);
    }
    refreshConflicts();
}

void ShortcutsDialog::refreshConflicts()
{
    const auto conflicts = reg_->conflicts();
    QSet<QString> bad;
    QStringList lines;
    for (auto it = conflicts.cbegin(); it != conflicts.cend(); ++it) {
        QStringList names;
        for (const QString &id : it.value()) {
            bad.insert(id);
            names << reg_->spec(id).name;
        }
        lines << QStringLiteral("%1: %2").arg(it.key(), names.join(QStringLiteral(", ")));
    }
    for (int r = 0; r < table_->rowCount(); ++r) {
        const QString id = table_->item(r, 0)->data(Qt::UserRole).toString();
        auto *edit = table_->cellWidget(r, 2);
        edit->setProperty("atajoRepetido", bad.contains(id));
        edit->setToolTip(bad.contains(id) ? QStringLiteral("Atajo repetido") : QString());
        edit->style()->unpolish(edit);
        edit->style()->polish(edit);
    }
    status_->setText(lines.isEmpty() ? QStringLiteral("Sin atajos repetidos.")
                                     : QStringLiteral("Atajos repetidos (solo funcionará uno): ") + lines.join(QStringLiteral(" · ")));
    status_->setProperty("aviso", !lines.isEmpty());
}

} // namespace adza::app
