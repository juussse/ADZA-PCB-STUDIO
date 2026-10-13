// SPDX-License-Identifier: MIT
#include "GcodeExportDialog.h"

#include "services/GcodeExport.h"
#include "services/ProjectModel.h"
#include "gcode/GcodeProgram.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSplitter>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace adza::app {

GcodeExportDialog::GcodeExportDialog(ProjectModel *model, const machine::MachineProfile &machine, QWidget *parent)
    : QDialog(parent), model_(model), machine_(machine)
{
    setWindowTitle(QStringLiteral("Exportar G-code (GRBL 1.1)"));
    resize(1100, 720);
    auto *v = new QVBoxLayout(this);

    auto *opts = new QGroupBox(QStringLiteral("Opciones"));
    auto *f = new QFormLayout(opts);
    name_ = new QLineEdit(defaultProgramName(*model));
    name_->setObjectName(QStringLiteral("nombrePrograma"));
    f->addRow(QStringLiteral("Nombre del programa:"), name_);
    single_ = new QRadioButton(QStringLiteral("Un solo archivo; el programa se detiene con M0 en cada pausa"));
    split_ = new QRadioButton(QStringLiteral("Un archivo por tramo entre pausas (cambie la herramienta y fije el cero Z entre archivos)"));
    split_->setObjectName(QStringLiteral("unArchivoPorTramo"));
    split_->setToolTip(QStringLiteral(
        "GRBL no permite mover los ejes ni medir con la sonda durante un M0. Si cambia de herramienta y\n"
        "usa otro programa de envío, separe el trabajo en archivos y fije el cero Z antes de cada uno."));
    (model->sequenceSettings().splitAtPauses ? split_ : single_)->setChecked(true);
    f->addRow(QStringLiteral("Archivos:"), single_);
    f->addRow(QString(), split_);
    auto *m = new QLabel(QStringLiteral("<span style='color:#555'>Máquina: <b>%1</b> · altura segura %2 mm · cambio de "
                                        "herramienta a Z%3 · espera del husillo %4 s</span>")
                             .arg(QString::fromStdString(machine.name).toHtmlEscaped())
                             .arg(machine.safeZ)
                             .arg(machine.toolChangeZ)
                             .arg(machine.spindleSpinup));
    f->addRow(m);
    v->addWidget(opts);

    summary_ = new QLabel;
    summary_->setTextFormat(Qt::RichText);
    v->addWidget(summary_);
    diag_ = new QLabel;
    diag_->setWordWrap(true);
    diag_->setTextFormat(Qt::RichText);
    diag_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diag_->setObjectName(QStringLiteral("diagnosticoExportacion"));
    v->addWidget(diag_);

    auto *split = new QSplitter;
    files_ = new QTreeWidget;
    files_->setObjectName(QStringLiteral("archivosExportacion"));
    files_->setHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Pasos"), QStringLiteral("Pausas"),
                             QStringLiteral("Líneas"), QStringLiteral("Tiempo")});
    files_->setRootIsDecorated(false);
    files_->header()->setSectionResizeMode(QHeaderView::ResizeToContents);
    preview_ = new QPlainTextEdit;
    preview_->setReadOnly(true);
    preview_->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    mono.setPointSizeF(9);
    preview_->setFont(mono);
    split->addWidget(files_);
    split->addWidget(preview_);
    split->setSizes({420, 680});
    v->addWidget(split, 1);

    auto *buttons = new QHBoxLayout;
    btnSim_ = new QPushButton(QStringLiteral("Simular"));
    btnSave_ = new QPushButton(QStringLiteral("Guardar…"));
    btnSave_->setDefault(true);
    auto *btnClose = new QPushButton(QStringLiteral("Cerrar"));
    buttons->addStretch();
    buttons->addWidget(btnSim_);
    buttons->addWidget(btnSave_);
    buttons->addWidget(btnClose);
    v->addLayout(buttons);

    connect(btnClose, &QPushButton::clicked, this, &QDialog::reject);
    connect(btnSave_, &QPushButton::clicked, this, &GcodeExportDialog::chooseAndSave);
    connect(btnSim_, &QPushButton::clicked, this, [this] {
        emit simulateRequested(result_.files);
        accept();
    });
    connect(single_, &QRadioButton::toggled, this, [this] {
        model_->setSplitAtPauses(split_->isChecked());
        rebuild();
    });
    connect(name_, &QLineEdit::editingFinished, this, &GcodeExportDialog::rebuild);
    connect(files_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *it) { showFile(it ? files_->indexOfTopLevelItem(it) : -1); });
    rebuild();
}

void GcodeExportDialog::rebuild()
{
    result_ = buildGcode(*model_, machine_, name_->text().trimmed(), split_->isChecked());
    QStringList rows;
    for (const auto &d : result_.diagnostics) {
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "#555";
        const QString tag = d.severity == Severity::Error ? "Error" : d.severity == Severity::Warning ? "Aviso" : "Info";
        rows << QStringLiteral("<span style='color:%1'><b>%2:</b> %3</span>")
                    .arg(c, tag, QString::fromStdString(d.message).toHtmlEscaped());
    }
    diag_->setText(rows.join(QStringLiteral("<br>")));
    files_->clear();
    double total = 0;
    for (const auto &f : result_.files) {
        auto *it = new QTreeWidgetItem(files_);
        it->setText(0, QString::fromStdString(f.name));
        it->setToolTip(0, QString::fromStdString(f.title + (f.beforeRunning.empty() ? "" : "\nAntes: " + f.beforeRunning)));
        it->setText(1, f.firstStep == f.lastStep ? QString::number(f.firstStep)
                                                 : QStringLiteral("%1–%2").arg(f.firstStep).arg(f.lastStep));
        it->setText(2, QString::number(f.pauses));
        it->setText(3, QString::number(f.lines));
        it->setText(4, QString::fromStdString(gcode::formatDuration(f.estimatedSeconds)));
        total += f.estimatedSeconds;
    }
    const bool ok = result_.ok();
    summary_->setText(ok ? QStringLiteral("<b>%1 archivo(s)</b> · %2 pausa(s)%3 · tiempo estimado <b>%4</b> (sin contar las pausas)")
                               .arg(result_.files.size())
                               .arg(result_.pauses)
                               .arg(result_.forcedPauses ? QStringLiteral(" (%1 obligatoria/s)").arg(result_.forcedPauses) : QString())
                               .arg(QString::fromStdString(gcode::formatDuration(total)))
                         : QStringLiteral("<span style='color:#c0392b'><b>No se puede exportar</b>: corrija los errores.</span>"));
    btnSave_->setEnabled(ok);
    btnSim_->setEnabled(ok);
    if (files_->topLevelItemCount())
        files_->setCurrentItem(files_->topLevelItem(0));
    else
        preview_->clear();
}

void GcodeExportDialog::showFile(int i)
{
    if (i < 0 || i >= static_cast<int>(result_.files.size())) {
        preview_->clear();
        return;
    }
    preview_->setPlainText(QString::fromStdString(result_.files[static_cast<size_t>(i)].text));
}

QStringList GcodeExportDialog::saveTo(const QString &directory, QString *error)
{
    return writeGcodeFiles(result_, directory, error);
}

void GcodeExportDialog::chooseAndSave()
{
    QSettings s;
    const QString startDir = s.value(QStringLiteral("rutas/gcode")).toString();
    QString target;
    if (result_.files.size() == 1) {
        target = QFileDialog::getSaveFileName(this, QStringLiteral("Guardar G-code"),
                                              QDir(startDir).filePath(QString::fromStdString(result_.files[0].name)),
                                              QStringLiteral("G-code (*.nc *.gcode *.ngc)"));
        if (target.isEmpty())
            return;
        // El nombre elegido pasa a ser el del programa (cabecera incluida)
        const QFileInfo fi(target);
        name_->setText(fi.completeBaseName());
        rebuild();
        if (!result_.ok())
            return;
        result_.files[0].name = fi.fileName().toStdString();
        target = fi.absolutePath();
    } else {
        target = QFileDialog::getExistingDirectory(this, QStringLiteral("Carpeta para los %1 archivos").arg(result_.files.size()),
                                                   startDir);
        if (target.isEmpty())
            return;
    }
    s.setValue(QStringLiteral("rutas/gcode"), target);
    QString err;
    const QStringList written = saveTo(target, &err);
    if (!err.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("Guardar G-code"), err);
        return;
    }
    QMessageBox::information(this, QStringLiteral("Guardar G-code"),
                             QStringLiteral("Se guardaron %1 archivo(s) en\n%2").arg(written.size()).arg(target));
}

} // namespace adza::app
