// SPDX-License-Identifier: MIT
#include "GcodeExportDialog.h"

#include "SafetyDialogs.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"
#include "gcode/GcodeProgram.h"

#include <QCheckBox>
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
    auto *how = new QLabel(QStringLiteral(
        "<span style='color:gray'>El trabajo se divide en <b>un archivo por herramienta</b> (se separa en cada pausa y "
        "en cada cambio de herramienta o de cara). Los archivos no tienen pausas: entre uno y otro se cambia la "
        "herramienta y se vuelve a fijar Z.</span>"));
    how->setWordWrap(true);
    f->addRow(how);
    folder_ = new QRadioButton(QStringLiteral("Archivos separados en una carpeta"));
    zip_ = new QRadioButton(QStringLiteral("Un ZIP con los archivos separados"));
    zip_->setObjectName(QStringLiteral("exportarZip"));
    {
        QSettings st;
        (st.value(QStringLiteral("exportar/zip"), false).toBool() ? zip_ : folder_)->setChecked(true);
    }
    f->addRow(QStringLiteral("Guardar como:"), folder_);
    f->addRow(QString(), zip_);
    auto *m = new QLabel(QStringLiteral("<span style='color:gray'>Máquina: <b>%1</b> · altura segura %2 mm · cambio de "
                                        "herramienta a Z%3 · espera del husillo %4 s</span>")
                             .arg(QString::fromStdString(machine.name).toHtmlEscaped())
                             .arg(machine.safeZ)
                             .arg(machine.toolChangeZ)
                             .arg(machine.spindleSpinup));
    f->addRow(m);
    apply_ = new QCheckBox(QStringLiteral("Aplicar las correcciones de calibración activadas en la pestaña Dispositivo"));
    apply_->setObjectName(QStringLiteral("aplicarCorrecciones"));
    apply_->setChecked(true);
    f->addRow(apply_);
    calibInfo_ = new QLabel;
    calibInfo_->setWordWrap(true);
    calibInfo_->setTextFormat(Qt::RichText);
    f->addRow(calibInfo_);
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
    files_->setHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Pasos"), QStringLiteral("Herramienta"),
                             QStringLiteral("Antes"), QStringLiteral("Líneas"), QStringLiteral("Tiempo")});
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
    connect(zip_, &QRadioButton::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("exportar/zip"), on); });
    connect(name_, &QLineEdit::editingFinished, this, &GcodeExportDialog::rebuild);
    connect(apply_, &QCheckBox::toggled, this, &GcodeExportDialog::rebuild);
    connect(files_, &QTreeWidget::currentItemChanged, this,
            [this](QTreeWidgetItem *it) { showFile(it ? files_->indexOfTopLevelItem(it) : -1); });
    rebuild();
}

void GcodeExportDialog::rebuild()
{
    result_ = buildGcode(*model_, machine_, name_->text().trimmed());
    if (result_.ok() && apply_->isChecked())
        applyCalibration(result_, *model_);
    {
        const auto &st = model_->calibration().settings;
        const QString hm = st.heightMap ? QStringLiteral("activado") : QStringLiteral("<b style='color:#c0392b'>desactivado</b>");
        calibInfo_->setText(apply_->isChecked()
                                ? QStringLiteral("<span style='color:gray'>Mapa de alturas: %1 · Alineación: %2 (se cambian en la "
                                                 "pestaña Dispositivo; solo se aplica lo que está medido)</span>")
                                      .arg(hm, QString::fromUtf8(calib::alignMethodName(st.align)))
                                : QStringLiteral("<b style='color:#c0392b'>Sin correcciones: G-code nominal</b>"));
    }
    QStringList rows;
    for (const auto &d : result_.diagnostics) {
        const QString c = d.severity == Severity::Error ? "#c0392b" : d.severity == Severity::Warning ? "#b9770e" : "gray";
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
        it->setText(2, QString::fromStdString(f.firstTool));
        it->setText(3, f.beforeRunning.empty() ? QStringLiteral("—")
                                               : (f.toolChange ? QStringLiteral("cambio de herramienta")
                                                  : f.sideChange ? QStringLiteral("voltear la placa")
                                                                 : QStringLiteral("pausa")));
        it->setToolTip(3, QString::fromStdString(f.beforeRunning));
        it->setText(4, QString::number(f.lines));
        it->setText(5, QString::fromStdString(gcode::formatDuration(f.estimatedSeconds)));
        total += f.estimatedSeconds;
    }
    const bool ok = result_.ok();
    summary_->setText(ok ? QStringLiteral("<b>%1 archivo(s)</b> · %2 cambio(s) o pausa(s) entre archivos · tiempo de "
                                          "máquina estimado <b>%3</b>")
                               .arg(result_.files.size())
                               .arg(result_.pauses)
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
    return writeGcodeFiles(result_, directory, name_->text().trimmed(), error);
}

bool GcodeExportDialog::saveZip(const QString &zipPath, QString *error)
{
    return writeGcodeZip(result_, zipPath, name_->text().trimmed(), error);
}

void GcodeExportDialog::setApplyCorrections(bool on)
{
    apply_->setChecked(on);
}

std::vector<calib::Notice> GcodeExportDialog::notices() const
{
    calib::ProjectCalibration pc = model_->calibration();
    if (!apply_->isChecked())
        pc.settings = calib::CorrectionSettings{};
    return calib::correctionNotices(pc, jobAreas(result_));
}

bool GcodeExportDialog::confirmNotices()
{
    return confirmCalibrationNotices(this, notices(), QStringLiteral("Guardar el G-code"));
}

bool GcodeExportDialog::zipSelected() const
{
    return zip_->isChecked();
}

void GcodeExportDialog::chooseAndSave()
{
    if (!confirmNotices())
        return;
    QSettings s;
    const QString startDir = s.value(QStringLiteral("rutas/gcode")).toString();
    const QString name = name_->text().trimmed().isEmpty() ? QStringLiteral("programa") : name_->text().trimmed();
    QString err;
    if (zip_->isChecked()) {
        QString target = QFileDialog::getSaveFileName(this, QStringLiteral("Guardar el trabajo como ZIP"),
                                                      QDir(startDir).filePath(name + QStringLiteral(".zip")),
                                                      QStringLiteral("ZIP (*.zip)"));
        if (target.isEmpty())
            return;
        if (!target.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
            target += QStringLiteral(".zip");
        s.setValue(QStringLiteral("rutas/gcode"), QFileInfo(target).absolutePath());
        if (!saveZip(target, &err)) {
            popup::warning(this, QStringLiteral("Guardar G-code"), err);
            return;
        }
        popup::info(this, QStringLiteral("Guardar G-code"),
                    QStringLiteral("Se guardó %1 con %2 archivo(s) de G-code y LEEME.txt.\n\nEjecútelos en orden; entre "
                                   "uno y otro cambie la herramienta y vuelva a fijar el cero Z.")
                        .arg(QFileInfo(target).fileName())
                        .arg(result_.files.size()));
        return;
    }
    const QString target = QFileDialog::getExistingDirectory(
        this, QStringLiteral("Carpeta para los %1 archivos").arg(result_.files.size()), startDir);
    if (target.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/gcode"), target);
    const QStringList written = saveTo(target, &err);
    if (!err.isEmpty()) {
        popup::warning(this, QStringLiteral("Guardar G-code"), err);
        return;
    }
    popup::info(this, QStringLiteral("Guardar G-code"),
                QStringLiteral("Se guardaron %1 archivo(s) en\n%2\n\nEjecútelos en orden (vea %3_LEEME.txt); entre uno "
                               "y otro cambie la herramienta y vuelva a fijar el cero Z.")
                    .arg(written.size())
                    .arg(target, name));
}

} // namespace adza::app
