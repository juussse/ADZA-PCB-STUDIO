// SPDX-License-Identifier: MIT
// Editor de los parámetros de una operación de manufactura.
#pragma once

#include "tools/Tool.h"

#include <QHash>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QSpinBox;
class QToolButton;
class QVBoxLayout;

namespace adza::cam {
struct OperationSpec;
}

namespace adza::app {

class ProjectModel;

class OperationEditor : public QWidget {
    Q_OBJECT
public:
    using LibraryFn = std::function<std::vector<tools::Tool>()>;
    OperationEditor(ProjectModel *model, LibraryFn library, QWidget *parent = nullptr);

    void setOperation(int index);
    int operation() const;
    /// Vuelve a cargar la lista de herramientas (tras editar la biblioteca).
    void refreshTools();
    /// Muestra solo los parámetros cuyo nombre contiene `text` (vacío: todos).
    void setFilter(const QString &text);
    /// Añade una sección plegable propia al final (p. ej. «Resultado»).
    void addSection(const QString &title, QWidget *content, bool expanded = true);
    /// Pliega o despliega una sección por su título; devuelve false si no existe.
    bool setSectionExpanded(const QString &title, bool expanded);
    QStringList visibleSections() const;

private:
    void populate();
    void collect();
    /// Parámetros de corte de la propia operación (avances, husillo, paso, profundidad, solapamiento).
    /// Se copian de la herramienta al elegirla y después son independientes de ella.
    void loadToolFields(const cam::OperationSpec &s);
    void collectToolFields();
    /// La herramienta tal como está guardada en la biblioteca (vacío si no está).
    std::optional<tools::Tool> savedTool(const cam::OperationSpec &s) const;
    /// Pone el valor en naranja (propiedad «valorDistinto») si difiere del guardado en la herramienta.
    /// Marca (naranja + flecha para restaurar) si el valor difiere del guardado en la
    /// herramienta. `savedValue` en las unidades de la casilla.
    void markDifferent(QDoubleSpinBox *b, bool differs, const QString &savedText, double savedValue);
    /// Casilla con su botón «restaurar el valor de la herramienta» a la derecha.
    QWidget *withReset(QDoubleSpinBox *b);
    void updateRows();
    void updateWidthInfo();
    void applyVisibility();
    int section(const QString &title, bool expanded = true, bool header = true);
    void addRow(int sec, const QString &label, QWidget *field, QWidget *key = nullptr);

    struct Section {
        QString title;
        QToolButton *header;
        QWidget *body;
        QFormLayout *form;
        bool custom = false;
    };
    struct Row {
        int sec;
        QString label;
        QWidget *field;             ///< lo que hay en la fila (la casilla o su contenedor)
        bool typeVisible = true;
        QWidget *key = nullptr;     ///< la casilla (para decidir la visibilidad por tipo)
    };
    QHash<QDoubleSpinBox *, QToolButton *> resetButtons_;
    QList<Section> sections_;
    QList<Row> rows_;
    QVBoxLayout *sectionsLayout_;
    QLineEdit *search_;
    QString filter_;
    QDoubleSpinBox *feedXY_, *feedZ_, *stepDown_, *spindle_;

    ProjectModel *model_;
    LibraryFn library_;
    std::string id_;            ///< operación editada (por identificador: los índices cambian)
    int index_ = -1;            ///< índice actual de id_ (se recalcula)
    bool loading_ = false;

    QLabel *type_;
    QLineEdit *name_;
    QComboBox *side_, *tool_, *boundary_, *contourSide_, *laserMode_;
    QDoubleSpinBox *travelZ_;
    QComboBox *laserPurpose_;
    QDoubleSpinBox *maskExpansion_, *refHoleX_, *refHoleY_;
    QCheckBox *linkPaths_;
    QCheckBox *skipCleared_;
    QDoubleSpinBox *depth_, *overlap_, *clearance_, *drillTol_, *breakthrough_, *tabWidth_, *tabHeight_, *hatch_, *cornerRadius_;
    QSpinBox *passes_, *tabCount_, *rings_;
    QCheckBox *plated_, *nonPlated_, *invert_;
    class FiducialEditor *fiducials_ = nullptr;
    QLabel *widthInfo_;
    // Pausa
    QLineEdit *pauseMsg_;
    QLabel *pauseInfo_;
    QCheckBox *automatic_, *recal_;
};

} // namespace adza::app
