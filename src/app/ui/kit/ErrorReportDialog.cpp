// SPDX-License-Identifier: MIT
#include "ErrorReportDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

namespace adza::app {

ErrorReportDialog::ErrorReportDialog(const QDateTime &when, const QImage &screenshot, QWidget *parent)
    : QDialog(parent), when_(when)
{
    setObjectName(QStringLiteral("dialogoReporteError"));
    setWindowTitle(QStringLiteral("Reportar error"));
    resize(440, 260);
    auto *lay = new QVBoxLayout(this);
    auto *time = new QLabel(QStringLiteral("Error a las %1").arg(when.toString(QStringLiteral("HH:mm:ss"))));
    time->setObjectName(QStringLiteral("horaReporte"));
    time->setToolTip(QStringLiteral("Se guarda con lo que se hizo justo antes en el programa."));
    lay->addWidget(time);
    text_ = new QPlainTextEdit;
    text_->setObjectName(QStringLiteral("descripcionReporte"));
    text_->setPlaceholderText(QStringLiteral("¿Qué pasó?"));
    lay->addWidget(text_, 1);
    shot_ = new QCheckBox(QStringLiteral("Adjuntar captura de la ventana"));
    shot_->setObjectName(QStringLiteral("capturaReporte"));
    shot_->setChecked(!screenshot.isNull());
    shot_->setEnabled(!screenshot.isNull());
    lay->addWidget(shot_);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Cancel);
    save_ = bb->addButton(QStringLiteral("Guardar reporte"), QDialogButtonBox::AcceptRole);
    save_->setObjectName(QStringLiteral("guardarReporte"));
    save_->setDefault(true);
    save_->setEnabled(false);
    connect(text_, &QPlainTextEdit::textChanged, this, [this] { save_->setEnabled(!text_->toPlainText().trimmed().isEmpty()); });
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    lay->addWidget(bb);
    text_->setFocus();
}

QString ErrorReportDialog::description() const
{
    return text_->toPlainText().trimmed();
}

bool ErrorReportDialog::attachScreenshot() const
{
    return shot_->isChecked();
}

} // namespace adza::app
