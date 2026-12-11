// SPDX-License-Identifier: MIT
// «Reportar error»: el usuario describe lo que falló. La hora es la del momento en que se
// pulsó el botón (no la de guardar), para ver en el registro de uso lo que se hizo justo antes.
#pragma once

#include <QDateTime>
#include <QDialog>
#include <QImage>

class QCheckBox;
class QPlainTextEdit;
class QPushButton;

namespace adza::app {

class ErrorReportDialog : public QDialog {
    Q_OBJECT
public:
    /// `when`: momento del error; `screenshot`: la ventana en ese momento (puede ir vacía).
    ErrorReportDialog(const QDateTime &when, const QImage &screenshot, QWidget *parent = nullptr);

    QString description() const;
    bool attachScreenshot() const;
    QDateTime when() const { return when_; }

private:
    QDateTime when_;
    QPlainTextEdit *text_;
    QCheckBox *shot_;
    QPushButton *save_;
};

} // namespace adza::app
