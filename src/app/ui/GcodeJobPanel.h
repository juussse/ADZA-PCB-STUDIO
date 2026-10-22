// SPDX-License-Identifier: MIT
// Panel «Programa G-code» (modo Sender estándar): archivos importados, su resumen y
// los avisos de la validación según GRBL, el material y la máquina.
#pragma once

#include <QGroupBox>

#include <memory>

class QLabel;
class QListWidget;
class QPushButton;
class QTreeWidget;

namespace adza::app {

class ProjectModel;
struct StandardJob;

class GcodeJobPanel : public QGroupBox {
    Q_OBJECT
public:
    explicit GcodeJobPanel(ProjectModel *model, QWidget *parent = nullptr);
    /// Resultado de la validación (lo calcula la ventana principal).
    void setJob(std::shared_ptr<const StandardJob> job);
    int selectedFile() const;

signals:
    void openRequested();

private:
    void refreshList();
    void showFile(int index);

    ProjectModel *model_;
    std::shared_ptr<const StandardJob> job_;
    QTreeWidget *files_;
    QListWidget *notes_;
    QLabel *summary_, *status_;
    QPushButton *open_, *remove_, *up_, *down_, *clear_;
};

} // namespace adza::app
