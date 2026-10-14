// SPDX-License-Identifier: MIT
#pragma once

#include "machine/MachineProfile.h"
#include "services/ImportService.h"

#include <QFutureWatcher>
#include <QMainWindow>

#include <atomic>
#include <memory>

class QAction;
class QComboBox;
class QLabel;
class QTabWidget;
class QTableWidget;
class QStackedWidget;
class QTreeWidget;

namespace adza::app {

class BoardSetupPanel;
class CalibrationPage;
class CncPage;
class DesignTransformPanel;
class OperationsPage;
class SimulationPage;
class LayerPanel;
class PcbViewer3D;
class ToolLibraryStore;
class MachineProfileStore;
class MessagesPanel;
class PcbViewer;
class ProjectModel;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    enum Tab { TabProject = 0, TabPreview, TabOperations, TabCalibration, TabSimulation, TabCnc };

    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Importa en segundo plano (archivos sueltos o ZIP).
    void importPaths(const QStringList &paths);
    void showTab(Tab t);
    bool isImporting() const;
    PcbViewer *viewer() const { return viewer_; }
    /// Captura del diálogo de perfiles de máquina (verificación automática).
    QPixmap grabMachineDialog();
    QPixmap grabToolDialog();
    /// Vistas de la previsualización.
    enum class View { Top, Bottom, ThreeD };
    void setView(View v);

    bool openProject(const QString &path);
    bool saveProjectAs(const QString &path);
    ProjectModel *model() const { return model_; }
    OperationsPage *operationsPage() const { return opsPage_; }
    SimulationPage *simulationPage() const { return simPage_; }
    CalibrationPage *calibrationPage() const { return calibPage_; }
    CncPage *cncPage() const { return cncPage_; }

signals:
    void importFinished();

protected:
    void closeEvent(QCloseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;

private:
    QWidget *buildProjectPage();
    QWidget *buildPreviewPage();
    QWidget *buildPlaceholder(const QString &title, const QString &stage, const QString &body);
    QWidget *buildCalibrationPage();
    QWidget *buildOperationsPage();
    void refreshToolSummary();
    void openToolLibrary();
    void updateTitle();
    bool maybeSave();
    void newProject();
    void chooseOpenProject();
    bool save();
    bool saveAs();
    void buildMenus();
    void onImportDone();
    void refreshFileTable();
    void reloadMachines();
    void setActiveMachine(const QString &name);
    void openMachineDialog();
    void chooseFiles();
    void chooseZip();

    ProjectModel *model_;
    std::unique_ptr<MachineProfileStore> store_;
    machine::MachineProfile machine_;

    QTabWidget *tabs_;
    PcbViewer *viewer_;
    PcbViewer3D *viewer3d_;
    QStackedWidget *viewStack_;
    BoardSetupPanel *boardPanel_;
    std::unique_ptr<ToolLibraryStore> toolStore_;
    QTreeWidget *toolSummary_ = nullptr;
    OperationsPage *opsPage_ = nullptr;
    SimulationPage *simPage_ = nullptr;
    CalibrationPage *calibPage_ = nullptr;
    CncPage *cncPage_ = nullptr;
    DesignTransformPanel *transformPanel_ = nullptr;
    QAction *actViewTop_ = nullptr;
    QAction *actViewBottom_ = nullptr;
    QAction *actView3D_ = nullptr;
    QList<QAction *> actions2D_;
    LayerPanel *layerPanel_;
    MessagesPanel *messages_;
    QTableWidget *fileTable_;
    QComboBox *machineCombo_;
    QLabel *machineSummary_;
    QLabel *statusCoords_;
    QLabel *statusMachine_;
    QLabel *statusCnc_;
    QLabel *statusMeasure_;

    QAction *actImport_;
    QAction *actImportZip_;

    QFutureWatcher<ImportResult> watcher_;
    std::shared_ptr<std::atomic_bool> cancel_;
    QStringList pendingPaths_;
};

} // namespace adza::app
