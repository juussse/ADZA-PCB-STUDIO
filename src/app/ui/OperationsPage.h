// SPDX-License-Identifier: MIT
// Pestaña Operaciones: secuencia de fabricación ordenada, editor, generación
// en segundo plano y visualización de trayectorias.
#pragma once

#include "cam/GrblPost.h"
#include "cam/Operation.h"
#include "machine/MachineProfile.h"
#include "services/ToolpathGraphics.h"

#include <QFutureWatcher>
#include <QTreeWidget>
#include <QWidget>

#include <deque>
#include <functional>
#include <memory>

class QCheckBox;
class QLabel;
class QPushButton;

namespace adza::app {

class OperationEditor;
class PcbViewer;
class ProjectModel;
class ToolLibraryStore;

/// Árbol de la secuencia: permite reordenar arrastrando.
class SequenceTree : public QTreeWidget {
    Q_OBJECT
public:
    using QTreeWidget::QTreeWidget;
signals:
    void reordered(const QStringList &idsInNewOrder);

protected:
    void dropEvent(QDropEvent *e) override;
};

struct GenerationOutput {
    std::shared_ptr<const cam::OperationResult> result;
    std::shared_ptr<const ToolpathGraphics> graphics;
};

class OperationsPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    OperationsPage(ProjectModel *model, ToolLibraryStore *tools, MachineFn machine, QWidget *parent = nullptr);

    int addOperation(cam::OperationType type);
    void selectOperation(int index);
    int selectedOperation() const;
    /// Mueve la seleccionada `delta` posiciones (−1 sube, +1 baja).
    void moveSelected(int delta);
    void generate(int index);
    void generateAll();
    bool isBusy() const;
    void refreshTools();
    PcbViewer *viewer() const { return viewer_; }
    /// Añade una pausa justo después de la operación seleccionada.
    int addPause();
    /// Abre el diálogo de exportación de G-code.
    void exportGcode();
    /// Genera el G-code en memoria y lo envía a la simulación (avisa si hay errores).
    void simulate();

signals:
    void generationFinished();
    void simulateRequested(const std::vector<cam::GcodeFile> &files);

private:
    void rebuildTree();
    void refreshRow(int index);
    void refreshChildren(QTreeWidgetItem *it, int index);
    void applyOrder(const QStringList &ids);
    void refreshSequenceInfo();
    void showResult(int index);
    void processQueue();
    void onGenerated();

    ProjectModel *model_;
    ToolLibraryStore *tools_;
    MachineFn machine_;

    SequenceTree *tree_;
    QPushButton *btnUp_, *btnDown_, *btnDup_, *btnDel_, *btnGen_, *btnGenAll_, *btnExport_, *btnSim_;
    QCheckBox *autoPauses_;
    QLabel *sequenceInfo_;
    QLabel *totals_;
    OperationEditor *editor_;
    QLabel *resultStats_;
    QLabel *resultDiag_;
    PcbViewer *viewer_;
    bool rebuilding_ = false;

    std::deque<std::string> queue_;
    std::string runningId_;
    quint64 runningRevision_ = 0;
    bool running_ = false;      ///< hay un cálculo lanzado cuyo resultado aún no se ha recogido
    QFutureWatcher<GenerationOutput> watcher_;
};

} // namespace adza::app
