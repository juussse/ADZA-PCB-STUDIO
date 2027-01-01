// SPDX-License-Identifier: MIT
// Panel «Programa G-code» (modo Sender estándar): archivos importados, su resumen y
// los avisos de la validación según GRBL, el material y la máquina.
#pragma once

#include "gcode/Transform.h"

#include <QGroupBox>
#include <QHash>
#include <QList>

#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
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
    /// Programa cuya colocación muestran y cambian los campos (el elegido o el primero).
    int placementTarget() const;
    /// Elige el programa `index` en la lista (sus campos de colocación).
    void selectProgram(int index);
    /// Programas a los que afecta la colocación (el elegido, su grupo o todos).
    QList<int> affectedPrograms() const;
    /// Quién aplica las colocaciones nuevas (una por programa); sin él, el modelo directamente. La
    /// ventana principal empareja así lo hecho del corte por secciones.
    using Applier = std::function<void(const QList<gcode::JobTransform> &, const QHash<QString, gcode::JobTransform> &)>;
    void setApplier(Applier a) { applier_ = std::move(a); }

signals:
    void openRequested();
    /// «Recargar»: sustituir el texto del programa `index` (lo hace la ventana principal).
    void reloadRequested(int index);
    /// Cambió el programa elegido o a quién afecta la colocación.
    void targetsChanged(const QList<int> &programs);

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
    QCheckBox *applyAll_ = nullptr;
    QLabel *placeTarget_ = nullptr;
    Applier applier_;
    /// Aplica las colocaciones (todas, una por programa).
    void commitTransforms(const QList<gcode::JobTransform> &t);
    void commitPlacement(const QList<gcode::JobTransform> &own, const QHash<QString, gcode::JobTransform> &groups);
    QList<gcode::JobTransform> ownTransforms() const;
    QHash<QString, gcode::JobTransform> groupTransforms() const;
    /// Los campos editan el grupo del programa elegido (no su colocación propia).
    bool editingGroup() const;
    QCheckBox *onlyProgram_ = nullptr;
    QCheckBox *tabs_ = nullptr;
    QSpinBox *tabCount_ = nullptr;
    QComboBox *kind_ = nullptr;     ///< fresa / láser del programa elegido (automático por defecto)
    QDoubleSpinBox *tabLength_ = nullptr, *tabHeight_ = nullptr;
    void populateTabs();
    void applyTabs();
    /// Desplaza los programas afectados (el elegido o, con «Aplicar a todos», todos).
    void shiftTargets(double ddx, double ddy);
    /// Caja de lo que corta el programa `index` ya colocado.
    bool programBounds(int index, double &x0, double &y0, double &x1, double &y1) const;
};

} // namespace adza::app
