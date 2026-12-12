// SPDX-License-Identifier: MIT
#pragma once

#include "services/Updater.h"

#include "gcode/Transform.h"
#include "board/WorkMaterial.h"
#include "machine/MachineProfile.h"
#include "services/ImportService.h"
#include "services/ProjectModel.h"

#include <QElapsedTimer>
#include <QFutureWatcher>
#include <QJsonObject>
#include <QMainWindow>

#include <atomic>
#include <memory>

class QAction;
class QHBoxLayout;
class QColor;
class QDockWidget;
class QComboBox;
class QLabel;
class QPushButton;
class QSplitter;
class QToolButton;
class QVBoxLayout;
class QTabBar;
class QTabWidget;
class QTableWidget;
class QStackedWidget;
class QTreeWidget;

namespace adza::app {

class UndoHistory;
class CommandRegistry;
class Ribbon;
class ViewBar;
class NotificationCenter;

class BoardSetupPanel;
class CalibrationPage;
class CncPage;
class DesignTransformPanel;
class GradientVeil;
class GcodeJobPanel;
class SectionPanel;
struct SectionsView;
struct StandardJob;
class MaterialPanel;
class FloatingPanel;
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
    /// Pestañas de flujo (barra superior). «Preparar» reúne el proyecto y la
    /// previsualización; los nombres antiguos se conservan como alias.
    enum Tab { TabPrepare = 0, TabOperations, TabSimulation, TabCnc, TabProject = TabPrepare, TabPreview = TabPrepare };

    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

    /// Importa en segundo plano (archivos sueltos o ZIP).
    void importPaths(const QStringList &paths);
    void showTab(Tab t);
    /// Página de inicio (proyectos recientes y creación rápida) / espacio de trabajo.
    void showHome();
    void showWork();
    bool isHomeVisible() const;
    /// Ayuda → Atajos de teclado (reasignables).
    void openShortcutsDialog();
    // ----- Pestañas de proyectos (varios archivos abiertos, como en Fusion) -----
    int documentCount() const;
    int currentDocument() const { return activeDoc_; }
    /// Pasa a otra pestaña; no se puede mientras se envía a la CNC o se generan trayectorias.
    bool switchDocument(int index);
    /// Pestaña nueva con un proyecto vacío (en el modo de trabajo actual) y pasa a ella.
    int addDocument();
    /// Cierra una pestaña (pregunta si guardar). La última se queda como proyecto vacío.
    bool closeDocument(int index);
    QTabBar *documentTabs() const { return docTabs_; }
    class NavigatorPanel *navigator(Tab t) const { return t == TabOperations ? navOps_ : navPrep_; }
    /// «Reportar error»: toma la hora y una captura en el acto y pide la descripción. Con
    /// `description` no vacía guarda sin preguntar (pruebas). Devuelve el reporte guardado.
    QJsonObject reportError(const QString &description = QString());
    /// Abre, por orden, las pestañas internas de `root` con esos títulos.
    static void showInnerTabs(QWidget *root, const QStringList &titles);
    class HomePage *homePage() const { return home_; }
    Tab currentTab() const;
    QWidget *page(Tab t) const;
    /// Esc escalonado: cancela lo que esté a medias en el visor, luego vuelve a «Desplazar»
    /// y después cierra la ventana flotante de la derecha. False si no había nada que hacer.
    bool handleEscape();
    /// Modo simple (solo lo esencial) o experto (todos los ajustes).
    void setExpertMode(bool expert);
    bool isExpertMode() const { return expert_; }
    /// Modo de trabajo: PCB o Sender estándar (G-code ya generado sobre un material base).
    /// Se guarda con el proyecto. Al cambiarlo, la interfaz se adapta con una transición.
    void setWorkMode(board::WorkMode m, bool animated = true);
    /// Cambio de modo pedido por el usuario: si el archivo ya tiene trabajo (capas, operaciones
    /// o programas), avisa que se borraría y ofrece crear un archivo nuevo en el otro modo;
    /// «Continuar» pide una segunda confirmación. `autoChoice` = respuesta en las pruebas
    /// (0 archivo nuevo, 1 continuar y borrar, 2 cancelar). Devuelve true si cambió el modo.
    /// Configuración → Buscar actualizaciones (con `known`, la ya encontrada al iniciar).
    void openUpdateDialog(const std::optional<update::Release> &known = std::nullopt);
    bool requestWorkMode(board::WorkMode m, int autoChoice = 2, bool autoConfirm = false);
    board::WorkMode workMode() const;
    /// Velo verde de la parte superior (modo Sender estándar).
    GradientVeil *modeVeil() const { return veil_; }
    /// Modo Sender estándar: añade programas G-code al proyecto (leídos de disco).
    void importGcode(const QStringList &paths);
    /// «Recargar G-code»: sustituye solo el texto del programa `index` por el de `path` y conserva
    /// todo lo demás (colocación, material, secciones, fiduciales, alineaciones, 1a, mapa…). Lo
    /// hecho se empareja por geometría (calib::remapDone). Antes muestra un resumen con los avisos
    /// y se puede cancelar. Se deshace con Edición → Deshacer.
    bool reloadGcode(int index, const QString &path);
    /// Colocación de cada programa (Preparar): con el corte por secciones, lo hecho se empareja por
    /// geometría, así que solo queda por hacer lo del programa que se movió.
    void applyProgramTransforms(const QList<gcode::JobTransform> &t);
    /// Igual, con la colocación de cada grupo.
    void applyPlacement(const QList<gcode::JobTransform> &own, const QHash<QString, gcode::JobTransform> &groups);
    /// Elige el archivo: si el de origen cambió en disco, lo ofrece; si no, un diálogo (por
    /// defecto, la misma ruta). `index` < 0: el elegido en la lista (o el único).
    void reloadGcodeInteractive(int index = -1);
    /// Resumen de la última recarga (lo que se mostró antes de aplicarla).
    QString lastReloadSummary() const { return lastReloadSummary_; }
    /// Último resultado de la validación del trabajo estándar (nulo en modo PCB).
    std::shared_ptr<const StandardJob> standardJob() const { return standardJob_; }
    /// Corte por secciones: el reparto actual (nulo si no está activado) y su panel.
    std::shared_ptr<const SectionsView> sectionsView() const { return sectionsView_; }
    SectionPanel *sectionPanel() const { return sectionPanel_; }
    void setThemeMode(bool dark);
    /// Color complementario de la interfaz (se recuerda). Ver → Color de acento.
    void setAccentColor(const QColor &c);
    /// «Enviar a la CNC…»: prepara el trabajo y abre el diálogo de envío.
    void openSendDialog();
    /// Preparar: panel lateral contraído en un riel de iconos; cada sección se
    /// abre entonces en una ventana flotante sobre el visor.
    void setSidebarCollapsed(bool collapsed);
    bool isSidebarCollapsed() const;
    /// Abre (o cierra, si ya estaba abierta) la sección `key` en la ventana
    /// flotante: maquina, placa, capas, colocacion, archivos.
    void toggleFloatingSection(const QString &key);
    QString floatingSection() const;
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
    ToolLibraryStore *toolLibraryStore() const { return toolStore_.get(); }
    SimulationPage *simulationPage() const { return simPage_; }
    CalibrationPage *calibrationPage() const;
    /// Recupera un mapa de alturas del historial (con confirmación). `id` = HeightMapRecord::id.
    bool recoverHeightMap(const QString &id);
    UndoHistory *history() const { return history_; }
    /// Registro único de comandos (id, nombre, icono, atajo, acción).
    CommandRegistry *commands() const { return commands_; }
    Ribbon *ribbon() const { return ribbon_; }
    NotificationCenter *notifications() const { return notifications_; }
    /// Abre en Operaciones la operación «Agujeros fiduciales» (posiciones de los fiduciales).
    void editFiducials();
    CncPage *cncPage() const { return cncPage_; }
    /// Perfil de la máquina activa.
    const machine::MachineProfile &machine() const { return machine_; }

signals:
    void importFinished();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;
    void closeEvent(QCloseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;

private:
    void fillHeightMapRecovery(class QMenu *menu);
    /// Ayuda → Registro de uso → Exportar reporte: ZIP con el resumen y las sesiones.
    void exportUsageReport();
    QWidget *buildTopBar();
    /// Rellena los grupos de la cinta (después de registrar los comandos).
    void fillRibbon();
    QWidget *buildPreparePage();
    QWidget *buildViewerPane();
    QWidget *buildRail();
    /// Adapta la interfaz al modo de trabajo del proyecto.
    void applyWorkMode(bool animated);
    /// Secciones de Preparar visibles según el modo de trabajo y el modo experto.
    void refreshSectionVisibility();
    /// Vuelve a validar el trabajo del modo estándar y lo pasa al panel, al visor y a Simular.
    void refreshStandardJob();
    /// Recalcula el reparto de las trayectorias entre las secciones y lo muestra.
    void refreshSections();
    void chooseGcodeFiles();
    void returnFloatingSection();
    QWidget *buildPlaceholder(const QString &title, const QString &stage, const QString &body);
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
    /// Registra en `commands_` todos los comandos de la ventana (menús, cinta y atajos).
    void registerCommands();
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

    QStackedWidget *pages_;
    QStackedWidget *rootStack_ = nullptr;
    class HomePage *home_ = nullptr;
    void createFromHome(const QString &kind);
    QList<QPushButton *> tabButtons_;
    QLabel *projectLabel_ = nullptr;
    QTabBar *docTabs_ = nullptr;
    class NavigatorPanel *navPrep_ = nullptr;
    class NavigatorPanel *navOps_ = nullptr;
    QList<ProjectDocument> docs_;   ///< la activa (activeDoc_) vive en model_; su entrada no se usa
    int activeDoc_ = 0;
    void refreshDocumentTabs();
    bool documentSwitchBlocked();
    class Ribbon *ribbon_ = nullptr;
    QToolButton *appMenuButton_ = nullptr;   ///< menú ≡ con los menús de siempre
    QToolButton *modeSelector_ = nullptr;    ///< Fresado PCB / Sender G-code
    QHBoxLayout *quickBar_ = nullptr;  ///< accesos rápidos (guardar, deshacer, rehacer)
    QToolButton *railImport_ = nullptr;
    GradientVeil *veil_ = nullptr;
    GcodeJobPanel *gcodePanel_ = nullptr;
    std::shared_ptr<const StandardJob> standardJob_;
    SectionPanel *sectionPanel_ = nullptr;
    std::shared_ptr<const SectionsView> sectionsView_;
    QAction *actMenuFab_ = nullptr, *actMenuZip_ = nullptr, *actMenuGcode_ = nullptr;
    bool animateMode_ = true;
    QAction *actDark_ = nullptr;
    // Preparar: panel lateral, riel y ventana flotante
    struct SideSection {
        QString key, title, icon, shortName;
        QWidget *widget = nullptr;
        int modes = kBothModes;     ///< modos de trabajo en los que se muestra
        QToolButton *railButton = nullptr;
    };
    static constexpr int kPcbMode = 1, kStandardMode = 2, kBothModes = 3;
    QList<SideSection> sections_;
    QVBoxLayout *sideLayout_ = nullptr;
    QStackedWidget *sideStack_ = nullptr;
    QSplitter *prepSplit_ = nullptr;
    FloatingPanel *floatPanel_ = nullptr;
    QWidget *viewArea_ = nullptr;
    int floating_ = -1;
    ViewBar *viewBar_ = nullptr;
    QLabel *toolbarCoords_ = nullptr;
    bool expert_ = true;
    PcbViewer *viewer_;
    PcbViewer3D *viewer3d_;
    QStackedWidget *viewStack_;
    BoardSetupPanel *boardPanel_;
    MaterialPanel *materialPanel_;
    std::unique_ptr<ToolLibraryStore> toolStore_;
    QTreeWidget *toolSummary_ = nullptr;
    OperationsPage *opsPage_ = nullptr;
    SimulationPage *simPage_ = nullptr;
    CncPage *cncPage_ = nullptr;
    DesignTransformPanel *transformPanel_ = nullptr;
    QAction *actViewTop_ = nullptr;
    QAction *actViewBottom_ = nullptr;
    QAction *actView3D_ = nullptr;
    QList<QAction *> actions2D_;
    /// Navegador: un clic resalta en el visor; marcas en naranja de la sección abierta.
    void navigatorSelected(class NavigatorPanel *nav, const QString &key);
    void refreshNavigatorMarks();
    QEvent *lastEscape_ = nullptr;
    bool programHighlight_ = false;
    void checkUpdatesAtStart();
    std::optional<update::Release> pendingRelease_;
    LayerPanel *layerPanel_;
    QDockWidget *messagesDock_ = nullptr;
    static constexpr int kWindowStateVersion = 2;
    MessagesPanel *messages_;
    QTableWidget *fileTable_;
    QComboBox *machineCombo_;
    QLabel *machineSummary_;
    QLabel *statusCoords_;
    QLabel *statusMachine_;
    QLabel *statusCnc_;
    QToolButton *notifyBtn_ = nullptr;
    QLabel *statusMeasure_;

    class UndoHistory *history_ = nullptr;
    class CommandRegistry *commands_ = nullptr;
    QString lastReloadSummary_;
    NotificationCenter *notifications_ = nullptr;
    QAction *actUndo_ = nullptr, *actRedo_ = nullptr;
    QAction *actImport_ = nullptr;
    QAction *actImportZip_ = nullptr;

    QFutureWatcher<ImportResult> watcher_;
    std::shared_ptr<std::atomic_bool> cancel_;
    QStringList pendingPaths_;
    QElapsedTimer importClock_;   ///< duración de la importación (registro de uso)
};

} // namespace adza::app
