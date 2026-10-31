// SPDX-License-Identifier: MIT
// Panel «Programa G-code» (modo Sender estándar): archivos importados, su resumen y
// los avisos de la validación según GRBL, el material y la máquina.
#pragma once

#include <QGroupBox>

#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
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
    /// «Recargar»: sustituir el texto del programa `index` (lo hace la ventana principal).
    void reloadRequested(int index);

private:
    void refreshList();
    void showFile(int index);
    /// Colocación en el material: campos ↔ proyecto.
    void populateTransform();
    void applyTransform();
    /// Caja de lo que cortan los programas ya colocados (false si no hay).
    bool placedBounds(double &x0, double &y0, double &x1, double &y1) const;

    ProjectModel *model_;
    std::shared_ptr<const StandardJob> job_;
    QTreeWidget *files_;
    QListWidget *notes_;
    QLabel *summary_, *status_;
    QPushButton *reload_ = nullptr;
    QPushButton *open_, *remove_, *up_, *down_, *clear_;
    QDoubleSpinBox *dx_, *dy_, *rotation_, *scale_;
    QCheckBox *mirrorX_, *mirrorY_;
    QComboBox *pivot_;
    QPushButton *rotLeft_, *rotRight_, *center_, *toOrigin_, *resetPlace_;
    bool loading_ = false;
};

} // namespace adza::app
