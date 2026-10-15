// SPDX-License-Identifier: MIT
// Editor de los parámetros de una operación de manufactura.
#pragma once

#include "tools/Tool.h"

#include <QWidget>

#include <functional>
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
    void updateRows();
    void updateWidthInfo();
    void applyVisibility();
    int section(const QString &title, bool expanded = true);
    void addRow(int sec, const QString &label, QWidget *field);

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
        QWidget *field;
        bool typeVisible = true;
    };
    QList<Section> sections_;
    QList<Row> rows_;
    QVBoxLayout *sectionsLayout_;
    QLineEdit *search_;
    QString filter_;
    QLabel *feedXY_, *feedZ_, *stepDown_, *spindle_;

    ProjectModel *model_;
    LibraryFn library_;
    std::string id_;            ///< operación editada (por identificador: los índices cambian)
    int index_ = -1;            ///< índice actual de id_ (se recalcula)
    bool loading_ = false;

    QLabel *type_;
    QLineEdit *name_;
    QComboBox *side_, *tool_, *boundary_, *contourSide_, *laserMode_;
    QDoubleSpinBox *depth_, *overlap_, *clearance_, *drillTol_, *breakthrough_, *tabWidth_, *tabHeight_, *hatch_;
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
