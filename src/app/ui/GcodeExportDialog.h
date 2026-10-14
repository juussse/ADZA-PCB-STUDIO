// SPDX-License-Identifier: MIT
// Exportación del G-code: comprobación previa, archivos resultantes, vista
// del texto y guardado.
#pragma once

#include "cam/GrblPost.h"
#include "machine/MachineProfile.h"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QTreeWidget;

namespace adza::app {

class ProjectModel;

class GcodeExportDialog : public QDialog {
    Q_OBJECT
public:
    GcodeExportDialog(ProjectModel *model, const machine::MachineProfile &machine, QWidget *parent = nullptr);

    const cam::PostResult &result() const { return result_; }
    /// Guarda en la carpeta indicada (sin preguntar). Devuelve las rutas.
    QStringList saveTo(const QString &directory, QString *error = nullptr);
    /// Guarda un ZIP con los archivos separados y el LEEME.txt.
    bool saveZip(const QString &zipPath, QString *error = nullptr);
    bool zipSelected() const;

signals:
    void simulateRequested(const std::vector<cam::GcodeFile> &files);

private:
    void rebuild();
    void showFile(int index);
    void chooseAndSave();

    ProjectModel *model_;
    machine::MachineProfile machine_;
    cam::PostResult result_;

    QLineEdit *name_;
    QRadioButton *folder_, *zip_;
    QLabel *diag_, *summary_;
    QTreeWidget *files_;
    QPlainTextEdit *preview_;
    QPushButton *btnSave_, *btnSim_;
};

} // namespace adza::app
