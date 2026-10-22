// SPDX-License-Identifier: MIT
#include "GcodeJobPanel.h"

#include "Icons.h"
#include "Theme.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

namespace {
int count(const Diagnostics &d, Severity s)
{
    int n = 0;
    for (const auto &x : d)
        n += x.severity == s;
    return n;
}

QColor severityColor(Severity s)
{
    return s == Severity::Error ? QColor(192, 57, 43) : s == Severity::Warning ? QColor(185, 119, 14) : QColor(120, 128, 140);
}
} // namespace

GcodeJobPanel::GcodeJobPanel(ProjectModel *model, QWidget *parent)
    : QGroupBox(QStringLiteral("Programa G-code"), parent), model_(model)
{
    setObjectName(QStringLiteral("panelGcode"));
    auto *v = new QVBoxLayout(this);

    auto *buttons = new QHBoxLayout;
    open_ = new QPushButton(icons::icon(QStringLiteral("plus"), Qt::white), QStringLiteral("Abrir G-code…"));
    open_->setObjectName(QStringLiteral("abrirGcode"));
    open_->setToolTip(QStringLiteral("Añadir programas G-code (Fusion y similares). También puede arrastrarlos a la ventana.\n"
                                     "Si hay varios, se ejecutan en este orden, con una pausa entre uno y otro."));
    theme::setRole(open_, theme::Role::Primary);
    up_ = new QPushButton(icons::icon(QStringLiteral("up")), QString());
    up_->setToolTip(QStringLiteral("Ejecutar antes"));
    down_ = new QPushButton(icons::icon(QStringLiteral("down")), QString());
    down_->setToolTip(QStringLiteral("Ejecutar después"));
    remove_ = new QPushButton(icons::icon(QStringLiteral("x")), QStringLiteral("Quitar"));
    remove_->setObjectName(QStringLiteral("quitarGcode"));
    clear_ = new QPushButton(icons::icon(QStringLiteral("trash"), QColor(192, 57, 43)), QString());
    clear_->setToolTip(QStringLiteral("Quitar todos los programas"));
    theme::setRole(clear_, theme::Role::Danger);
    buttons->addWidget(open_, 2);
    buttons->addWidget(up_);
    buttons->addWidget(down_);
    buttons->addWidget(remove_, 1);
    buttons->addWidget(clear_);
    v->addLayout(buttons);

    files_ = new QTreeWidget;
    files_->setObjectName(QStringLiteral("listaGcode"));
    files_->setHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Líneas"), QStringLiteral("Tiempo"), QStringLiteral("Estado")});
    files_->setRootIsDecorated(false);
    files_->setMinimumHeight(72);
    files_->setMaximumHeight(110);
    files_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int c = 1; c < 4; ++c)
        files_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    v->addWidget(files_);

    summary_ = new QLabel;
    summary_->setObjectName(QStringLiteral("resumenGcode"));
    summary_->setWordWrap(true);
    summary_->setTextFormat(Qt::RichText);
    v->addWidget(summary_);

    // Lista (no árbol): ajusta el aviso entero en varias líneas y recalcula la altura al estrecharse
    notes_ = new QListWidget;
    notes_->setObjectName(QStringLiteral("avisosGcode"));
    notes_->setWordWrap(true);
    notes_->setTextElideMode(Qt::ElideNone);
    notes_->setResizeMode(QListView::Adjust);
    notes_->setUniformItemSizes(false);
    notes_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    notes_->setMinimumHeight(190);
    v->addWidget(notes_, 1);

    status_ = new QLabel;
    status_->setObjectName(QStringLiteral("estadoGcode"));
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::RichText);
    v->addWidget(status_);

    connect(open_, &QPushButton::clicked, this, &GcodeJobPanel::openRequested);
    connect(remove_, &QPushButton::clicked, this, [this] { model_->removeGcodeProgram(selectedFile()); });
    connect(up_, &QPushButton::clicked, this, [this] {
        const int i = selectedFile();
        model_->moveGcodeProgram(i, i - 1);
        if (i > 0)
            files_->setCurrentItem(files_->topLevelItem(i - 1));
    });
    connect(down_, &QPushButton::clicked, this, [this] {
        const int i = selectedFile();
        model_->moveGcodeProgram(i, i + 1);
        if (i + 1 < files_->topLevelItemCount())
            files_->setCurrentItem(files_->topLevelItem(i + 1));
    });
    connect(clear_, &QPushButton::clicked, this, [this] {
        if (!model_->gcodePrograms().isEmpty()
            && QMessageBox::question(this, QStringLiteral("Quitar programas"), QStringLiteral("¿Quitar todos los programas G-code?"))
                   == QMessageBox::Yes)
            model_->clearGcodePrograms();
    });
    connect(files_, &QTreeWidget::currentItemChanged, this, [this] { showFile(selectedFile()); });
    refreshList();
}

int GcodeJobPanel::selectedFile() const
{
    auto *it = files_->currentItem();
    return it ? files_->indexOfTopLevelItem(it) : -1;
}

void GcodeJobPanel::setJob(std::shared_ptr<const StandardJob> job)
{
    job_ = std::move(job);
    refreshList();
}

void GcodeJobPanel::refreshList()
{
    const int keep = std::max(0, selectedFile());
    files_->clear();
    const auto &srcs = model_->gcodePrograms();
    for (int i = 0; i < srcs.size(); ++i) {
        auto *it = new QTreeWidgetItem;
        it->setText(0, QStringLiteral("%1. %2").arg(i + 1).arg(srcs[i].name));
        it->setToolTip(0, srcs[i].origin.isEmpty() ? srcs[i].name : srcs[i].origin);
        if (job_ && i < static_cast<int>(job_->programs.size())) {
            const auto &p = *job_->programs[static_cast<size_t>(i)];
            const auto &d = job_->fileDiagnostics[static_cast<size_t>(i)];
            it->setText(1, QString::number(p.lineCount));
            it->setText(2, QString::fromStdString(gcode::formatDuration(p.totalSeconds)));
            const int e = count(d, Severity::Error), w = count(d, Severity::Warning);
            it->setText(3, e ? QStringLiteral("%1 error(es)").arg(e)
                             : w ? QStringLiteral("%1 aviso(s)").arg(w) : QStringLiteral("Correcto"));
            it->setForeground(3, e ? severityColor(Severity::Error) : w ? severityColor(Severity::Warning) : QColor(30, 132, 73));
        }
        files_->addTopLevelItem(it);
    }
    const bool any = !srcs.isEmpty();
    for (auto *b : {remove_, up_, down_, clear_})
        b->setEnabled(any);
    if (any)
        files_->setCurrentItem(files_->topLevelItem(std::min(keep, static_cast<int>(srcs.size()) - 1)));
    else
        showFile(-1);

    // Estado general: los errores impiden enviar; las advertencias, no
    if (!any) {
        status_->setText(QStringLiteral("<span style='color:gray'>Abra el programa G-code generado con Fusion u otro CAM. "
                                        "Se valida según GRBL 1.1 y se comprueba contra el material y la máquina.</span>"));
    } else if (job_) {
        const int e = count(job_->job.diagnostics, Severity::Error);
        const int w = count(job_->job.diagnostics, Severity::Warning);
        status_->setText(e ? QStringLiteral("<span style='color:#c0392b'><b>%1 error(es)</b>: GRBL no lo ejecutaría; no se "
                                            "puede enviar hasta corregirlos.</span>").arg(e)
                           : w ? QStringLiteral("<span style='color:#b9770e'>%1 advertencia(s): revíselas; se puede enviar igual.</span>").arg(w)
                               : QStringLiteral("<span style='color:#1e8449'>Listo para enviar: sin errores ni advertencias.</span>"));
    }
}

void GcodeJobPanel::showFile(int index)
{
    notes_->clear();
    if (!job_ || index < 0 || index >= static_cast<int>(job_->programs.size())) {
        summary_->clear();
        return;
    }
    const auto &p = *job_->programs[static_cast<size_t>(index)];
    const int changes = job_->toolChanges[static_cast<size_t>(index)];
    QString s = QStringLiteral("<b>%1</b> líneas · %2 movimientos · <b>%3</b><br>")
                    .arg(p.lineCount)
                    .arg(p.moves.size())
                    .arg(QString::fromStdString(gcode::formatDuration(p.totalSeconds)));
    if (p.hasBounds)
        s += QStringLiteral("X %1 … %2 · Y %3 … %4 · Z %5 … %6 mm")
                 .arg(p.minX, 0, 'f', 2)
                 .arg(p.maxX, 0, 'f', 2)
                 .arg(p.minY, 0, 'f', 2)
                 .arg(p.maxY, 0, 'f', 2)
                 .arg(p.minZ, 0, 'f', 2)
                 .arg(p.maxZ, 0, 'f', 2);
    if (changes > 0)
        s += QStringLiteral("<br>%1 cambio(s) de herramienta → pausa M0").arg(changes);
    if (p.pauseCount > changes)
        s += QStringLiteral("<br>%1 pausa(s) M0 del propio programa").arg(p.pauseCount - changes);
    summary_->setText(s);
    for (const auto &d : job_->fileDiagnostics[static_cast<size_t>(index)]) {
        if (d.severity == Severity::Info)
            continue;
        auto *it = new QListWidgetItem(icons::icon(QStringLiteral("warn"), severityColor(d.severity)),
                                       (d.line > 0 ? QStringLiteral("Línea %1 · ").arg(d.line) : QString())
                                           + QString::fromStdString(d.message));
        it->setForeground(severityColor(d.severity));
        it->setData(Qt::UserRole, d.line);
        notes_->addItem(it);
    }
    if (notes_->count() == 0) {
        auto *it = new QListWidgetItem(QStringLiteral("Sin avisos para GRBL 1.1 ni para el material"));
        it->setForeground(QColor(30, 132, 73));
        notes_->addItem(it);
    }
}

} // namespace adza::app
