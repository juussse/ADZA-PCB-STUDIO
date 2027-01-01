// SPDX-License-Identifier: MIT
#include "MainWindow.h"
#include "UpdateDialog.h"

#include "BoardSetupPanel.h"
#include "CalibrationPage.h"
#include "CncPage.h"
#include "DesignTransformPanel.h"
#include "OperationsPage.h"
#include "CenterFrameTool.h"
#include "LayerPanel.h"
#include "MaterialPanel.h"
#include "GcodeJobPanel.h"
#include "SectionPanel.h"
#include "MachineProfileDialog.h"
#include "MessagesPanel.h"
#include "Notifications.h"
#include "PcbViewer.h"
#include "PcbViewer3D.h"
#include "SimulationPage.h"
#include "Theme.h"
#include "services/JobSender.h"
#include "SafetyDialogs.h"
#include "Icons.h"
#include "Controls.h"
#include "services/GcodeExport.h"
#include "services/HeightMapHistory.h"
#include "ToolLibraryDialog.h"
#include "services/ProjectFile.h"
#include "services/ToolLibraryStore.h"
#include "services/MachineProfileStore.h"
#include "services/ProjectModel.h"
#include "services/UndoHistory.h"
#include "services/UsageLog.h"
#include "kit/CommandRegistry.h"
#include "kit/Ribbon.h"
#include "kit/ViewBar.h"
#include "HomePage.h"
#include "kit/ShortcutsDialog.h"
#include "kit/ErrorReportDialog.h"
#include "kit/NavigatorPanel.h"
#include "services/RecentProjects.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QButtonGroup>
#include <QCloseEvent>
#include <QComboBox>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGraphicsOpacityEffect>
#include <QPropertyAnimation>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QMenu>
#include <QStyle>
#include <QSettings>
#include <optional>
#include <QSet>
#include <QRegularExpression>
#include <QSplitter>
#include <QTimer>
#include <QStackedWidget>
#include <QDesktopServices>
#include <QColorDialog>
#include <QDateTime>
#include <QDir>
#include <QProcess>
#include <QJsonArray>
#include <QStandardPaths>
#include <QUrl>
#include <QTreeWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QtConcurrent/QtConcurrentRun>

namespace adza::app {

namespace {
const char *kFileFilter =
    "Archivos de fabricación (*.gbr *.ger *.gbx *.pho *.art *.gtl *.gbl *.gts *.gbs *.gto *.gbo *.gtp *.gbp "
    "*.gko *.gm1 *.gml *.g1 *.g2 *.g3 *.g4 *.cmp *.sol *.stc *.sts *.plc *.pls *.dim *.drl *.xln *.exc *.drd "
    "*.txt *.nc *.zip);;Gerber (*.gbr *.ger *.gbx *.g*);;Excellon (*.drl *.xln *.exc *.drd *.txt);;"
    "ZIP (*.zip);;Todos los archivos (*)";

/// Muestra u oculta un control de una barra encogiendo o estirando su ancho.
void animateVisible(QWidget *w, bool show, bool animated)
{
    if (auto *old = w->findChild<QPropertyAnimation *>(QStringLiteral("animacionAncho"), Qt::FindDirectChildrenOnly))
        old->stop();   // se borra sola (DeleteWhenStopped)
    if (!animated || !w->window()->isVisible()) {
        w->setMaximumWidth(QWIDGETSIZE_MAX);
        w->setVisible(show);
        return;
    }
    if (show == w->isVisible() && w->maximumWidth() == QWIDGETSIZE_MAX)
        return;
    auto *a = new QPropertyAnimation(w, "maximumWidth", w);
    a->setObjectName(QStringLiteral("animacionAncho"));
    a->setDuration(320);
    a->setEasingCurve(QEasingCurve::InOutCubic);
    const int full = std::max(1, w->sizeHint().width());
    if (show) {
        w->setMaximumWidth(0);
        w->setVisible(true);
        a->setStartValue(0);
        a->setEndValue(full);
    } else {
        a->setStartValue(std::max(1, w->width()));
        a->setEndValue(0);
    }
    QObject::connect(a, &QPropertyAnimation::finished, w, [w, show] {
        w->setVisible(show);
        w->setMaximumWidth(QWIDGETSIZE_MAX);
    });
    a->start(QAbstractAnimation::DeleteWhenStopped);
}

/// Aparición suave de un panel (opacidad de 0 a 1); el efecto se quita al terminar.
void fadeIn(QWidget *w, int ms)
{
    if (!w->isVisible())
        return;
    auto *eff = new QGraphicsOpacityEffect(w);
    eff->setOpacity(0.0);
    w->setGraphicsEffect(eff);
    auto *a = new QPropertyAnimation(eff, "opacity", w);
    a->setDuration(ms);
    a->setStartValue(0.0);
    a->setEndValue(1.0);
    a->setEasingCurve(QEasingCurve::OutCubic);
    QObject::connect(a, &QPropertyAnimation::finished, w, [w] { w->setGraphicsEffect(nullptr); });
    a->start(QAbstractAnimation::DeleteWhenStopped);
}

QLabel *note(const QString &html)
{
    auto *l = new QLabel(html);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    return l;
}
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent),
      model_(new ProjectModel(this)),
      store_(std::make_unique<MachineProfileStore>()),
      toolStore_(std::make_unique<ToolLibraryStore>())
{
    installWheelGuard();   // la rueda no cambia valores sin hacer clic antes
    history_ = new UndoHistory(model_, this);
    commands_ = new CommandRegistry(this);
    setWindowTitle(QStringLiteral("Adza PCB Studio"));
    setAcceptDrops(true);
    resize(1400, 880);

    viewer_ = new PcbViewer(model_);
    viewer3d_ = new PcbViewer3D(model_);
    layerPanel_ = new LayerPanel(model_);
    boardPanel_ = new BoardSetupPanel(model_);
    materialPanel_ = new MaterialPanel(model_);
    gcodePanel_ = new GcodeJobPanel(model_);
    connect(gcodePanel_, &GcodeJobPanel::openRequested, this, &MainWindow::chooseGcodeFiles);
    connect(gcodePanel_, &GcodeJobPanel::reloadRequested, this, [this](int i) { reloadGcodeInteractive(i); });
    gcodePanel_->setApplier([this](const QList<gcode::JobTransform> &t, const QHash<QString, gcode::JobTransform> &g) {
        applyPlacement(t, g);
    });
    // Arrastrar un programa en el visor (Mayús + arrastrar): su desplazamiento
    connect(viewer_, &PcbViewer::programDragged, this, [this](int i, double dx, double dy) {
        QList<gcode::JobTransform> ts;
        QHash<QString, gcode::JobTransform> gs;
        for (const QString &g : model_->placementGroups())
            gs.insert(g, model_->groupTransform(g));
        const QString grp = i >= 0 && i < model_->gcodePrograms().size() ? model_->gcodePrograms()[i].group : QString();
        for (int k = 0; k < model_->gcodePrograms().size(); ++k) {
            auto t = model_->programTransform(k);
            if (k == i && grp.isEmpty())
                t.dx += dx, t.dy += dy;
            ts << t;
        }
        if (!grp.isEmpty())
            gs[grp].dx += dx, gs[grp].dy += dy;   // en un grupo: se mueve el grupo entero
        applyPlacement(ts, gs);
        gcodePanel_->selectProgram(i);
    });
    sectionPanel_ = new SectionPanel(model_, [this] { return machine_; });
    connect(sectionPanel_, &SectionPanel::selectedSectionChanged, this, [this](int i) {
        viewer_->setSelectedSection(i);
        refreshSections();   // las de la sección elegida, resaltadas
    });
    connect(viewer_, &PcbViewer::sectionClicked, sectionPanel_, &SectionPanel::setSelectedSection);
    connect(sectionPanel_, &SectionPanel::placeFiducialsRequested, viewer_, &PcbViewer::setPlacingFiducials);
    connect(viewer_, &PcbViewer::placingFinished, sectionPanel_, &SectionPanel::placingFinished);
    connect(model_, &ProjectModel::sectionsChanged, this, &MainWindow::refreshSections);
    // Al empezar o acabar un ensayo: deshacer no debe mezclar lo del ensayo con lo real
    connect(model_, &ProjectModel::rehearsalChanged, this, [this] { history_->clear(); });
    transformPanel_ = new DesignTransformPanel(model_);

    pages_ = new QStackedWidget;
    pages_->addWidget(buildPreparePage());
    pages_->addWidget(buildOperationsPage());
    simPage_ = new SimulationPage([this] { return machine_; },
                                  [this] {
                                      SimulationPage::Stock s;
                                      if (model_->isStandardMode()) {
                                          // Material base: sin cobre; Z = 0 en su superficie
                                          const auto &m = model_->material();
                                          s.width = m.width;
                                          s.height = m.height;
                                          s.thickness = m.thickness;
                                          s.copper = 0;
                                          s.copperOnTopSide = false;
                                          const auto top = board::materialSurfaceColor(m.type);
                                          const auto deep = board::materialDeepColor(m.type);
                                          s.customMaterial = true;
                                          s.surface = QColor(top.r, top.g, top.b);
                                          s.deep = QColor(deep.r, deep.g, deep.b);
                                          return s;
                                      }
                                      s.width = model_->board().stockWidth;
                                      s.height = model_->board().stockHeight;
                                      s.thickness = model_->board().thickness;
                                      s.copper = model_->board().copperThickness;
                                      s.doubleSided = model_->board().sides == board::Sides::Double;
                                      s.copperOnTopSide = model_->board().singleSidedCopper == board::CopperSide::Top;
                                      s.flip = model_->board().flipAxis;
                                      return s;
                                  });
    pages_->addWidget(simPage_);
    cncPage_ = new CncPage(model_, [this] { return machine_; });
    // El desfase de la sonda (calibrado en Dispositivo) se guarda en el perfil de máquina
    if (auto *cal = calibrationPage())
        cal->setMachineSaver([this](const machine::MachineProfile &p) {
            QString err;
            const QString name = QString::fromStdString(p.name);
            if (store_->save(p, &err, name))
                machine_ = p;
            else
                messages_->addMessage(Severity::Error, QStringLiteral("Perfil de máquina"), err);
        });
    pages_->addWidget(cncPage_);
    // «Ajustes de GRBL → Copiar al perfil»: se guarda el perfil activo con los valores de la máquina
    connect(cncPage_, &CncPage::profileUpdateRequested, this, [this](const machine::MachineProfile &p) {
        QString err;
        if (!store_->save(p, &err, QString::fromStdString(machine_.name))) {
            QMessageBox::warning(this, QStringLiteral("Perfil de máquina"), err);
            return;
        }
        setActiveMachine(QString::fromStdString(p.name));
        statusBar()->showMessage(QStringLiteral("Perfil «%1» actualizado con los ajustes de GRBL").arg(QString::fromStdString(p.name)), 6000);
    });

    // La barra de arriba (menú, pestañas de los proyectos abiertos, configuración) queda fuera
    // de la pila: en Inicio se siguen viendo los proyectos abiertos para volver a ellos con un
    // clic. Solo el cuerpo de la cinta (pestañas y comandos) se oculta en Inicio.
    auto *central = new QWidget;
    auto *cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    cl->addWidget(buildTopBar());
    // Raíz: página de inicio (proyectos recientes y creación rápida) o espacio de trabajo
    home_ = new HomePage;
    rootStack_ = new QStackedWidget;
    rootStack_->addWidget(home_);
    rootStack_->addWidget(pages_);
    rootStack_->setCurrentWidget(pages_);
    cl->addWidget(rootStack_, 1);
    setCentralWidget(central);
    connect(home_, &HomePage::createRequested, this, &MainWindow::createFromHome);
    connect(home_, &HomePage::openRequested, this, [this](const QString &path) {
        if (maybeSave() && openProject(path))
            showWork();
    });
    connect(home_, &HomePage::browseRequested, this, [this] {
        chooseOpenProject();
        if (!model_->filePath().isEmpty())
            showWork();
    });
    connect(home_, &HomePage::toolsRequested, this, [this] { openToolLibrary(); });
    connect(home_, &HomePage::machinesRequested, this, [this] { openMachineDialog(); });
    // Registro de uso: la página actual acompaña a cada evento
    auto notePage = [this](int i) {
        if (i >= 0 && i < tabButtons_.size())
            UsageLog::instance().setPage(tabButtons_[i]->text());
    };
    connect(pages_, &QStackedWidget::currentChanged, this, notePage);
    connect(opsPage_, &OperationsPage::generationFinished, this, [] {
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("generar_terminado")}});
    });
    notePage(pages_->currentIndex());
    // Modo Sender estándar: velo verde en la sexta parte superior de la ventana
    veil_ = new GradientVeil(this);
    veil_->setCoverage(1.0 / 6.0);
    connect(model_, &ProjectModel::workModeChanged, this, [this] {
        applyWorkMode(animateMode_);
        refreshStandardJob();
    });
    connect(model_, &ProjectModel::gcodeChanged, this, &MainWindow::refreshStandardJob);
    connect(model_, &ProjectModel::materialChanged, this, &MainWindow::refreshStandardJob);
    connect(model_, &ProjectModel::jobTransformChanged, this, &MainWindow::refreshStandardJob);
    connect(simPage_, &SimulationPage::reloadRequested, this, [this] {
        if (model_->isStandardMode())
            refreshStandardJob();   // vuelve a leer los programas del proyecto
        else
            opsPage_->simulate();
    });
    connect(cncPage_, &CncPage::exportRequested, opsPage_, &OperationsPage::exportGcode);
    connect(cncPage_, &CncPage::editFiducialsRequested, this, &MainWindow::editFiducials);

    // Panel de mensajes
    messages_ = new MessagesPanel;
    auto *dock = new QDockWidget(QStringLiteral("Mensajes"), this);
    dock->setObjectName(QStringLiteral("dockMensajes"));
    dock->setWidget(messages_);
    // Fijo abajo: no se puede arrastrar fuera de la ventana ni dejar flotando. Al estirar
    // el divisor no baja de una altura mínima, y si se cierra vuelve desde Ver → Mensajes.
    dock->setFeatures(QDockWidget::DockWidgetClosable);
    dock->setAllowedAreas(Qt::BottomDockWidgetArea);
    messages_->setMinimumHeight(90);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    resizeDocks({dock}, {150}, Qt::Vertical);
    messagesDock_ = dock;
    // Los mensajes se muestran como notificaciones en burbuja; el panel queda como historial
    notifications_ = new NotificationCenter(centralWidget());
    connect(messages_, &MessagesPanel::added, notifications_, &NotificationCenter::notifyMessages);
    // Advertencias de la secuencia (orden de las operaciones): como notificación, no como texto fijo
    connect(opsPage_, &OperationsPage::sequenceWarnings, this, [this](const QStringList &msgs) {
        for (const QString &m : msgs)
            notifications_->notify(Severity::Warning, QStringLiteral("Secuencia"), m);
    });
    connect(notifications_, &NotificationCenter::historyRequested, this, [this] {
        messagesDock_->show();
        messagesDock_->raise();
    });

    // Barra de estado
    statusCoords_ = new QLabel(QStringLiteral("X —  Y —"));
    statusCoords_->setMinimumWidth(210);
    statusMeasure_ = new QLabel;
    statusMachine_ = new QLabel;
    statusCnc_ = new QLabel(QStringLiteral("CNC: sin conexión"));
    connect(cncPage_, &CncPage::machineStatusChanged, statusCnc_, &QLabel::setText);
    statusCnc_->setToolTip(QStringLiteral("La comunicación con la máquina se implementará en la Etapa G."));
    statusBar()->addWidget(statusCoords_);
    statusBar()->addWidget(statusMeasure_, 1);
    statusBar()->addPermanentWidget(statusMachine_);
    statusBar()->addPermanentWidget(statusCnc_);
    // Botón para mostrar u ocultar las notificaciones (como el de la barra de Qt Creator)
    notifyBtn_ = new QToolButton;
    notifyBtn_->setObjectName(QStringLiteral("botonNotificaciones"));
    notifyBtn_->setCheckable(true);
    notifyBtn_->setChecked(true);
    notifyBtn_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    notifyBtn_->setIcon(icons::icon(QStringLiteral("bell")));
    notifyBtn_->setIconSize(QSize(14, 14));
    auto refreshNotifyBtn = [this](int count, int errors) {
        notifyBtn_->setText(count > 0 ? QString::number(count) : QString());
        notifyBtn_->setStyleSheet(errors > 0 ? QStringLiteral("color: #D64545; font-weight: 700;") : QString());
        notifyBtn_->setToolTip(QStringLiteral("%1 las notificaciones (%2 abiertas%3).\n"
                                              "El historial completo está en Ver → Historial de mensajes.")
                                   .arg(notifyBtn_->isChecked() ? QStringLiteral("Ocultar") : QStringLiteral("Mostrar"))
                                   .arg(count)
                                   .arg(errors > 0 ? QStringLiteral(", %1 de error").arg(errors) : QString()));
    };
    refreshNotifyBtn(0, 0);
    connect(notifications_, &NotificationCenter::countChanged, this, refreshNotifyBtn);
    connect(notifyBtn_, &QToolButton::toggled, this, [this, refreshNotifyBtn](bool on) {
        notifications_->setShown(on);
        refreshNotifyBtn(notifications_->count(), 0);
        int errors = 0;
        for (auto *n : notifications_->visibleNotifications())
            errors += n->severity() == Severity::Error ? 1 : 0;
        refreshNotifyBtn(notifications_->count(), errors);
    });
    statusBar()->addPermanentWidget(notifyBtn_);

    connect(viewer_, &PcbViewer::cursorMoved, this, [this](const QPointF &w) {
        statusCoords_->setText(QStringLiteral("X %1  Y %2 mm").arg(w.x(), 0, 'f', 3).arg(w.y(), 0, 'f', 3));
    });
    connect(viewer_, &PcbViewer::cursorLeft, this, [this] { statusCoords_->setText(QStringLiteral("X —  Y —")); });
    connect(viewer_, &PcbViewer::measurementChanged, this,
            [this](const QString &t) { statusMeasure_->setText(t.isEmpty() ? QString() : QStringLiteral("Medición: ") + t); });
    connect(model_, &ProjectModel::layersReset, this, &MainWindow::refreshFileTable);
    connect(model_, &ProjectModel::layerChanged, this, [this](int) { refreshFileTable(); });
    connect(&watcher_, &QFutureWatcher<ImportResult>::finished, this, &MainWindow::onImportDone);
    connect(model_, &ProjectModel::modifiedChanged, this, [this](bool) { updateTitle(); });

    buildMenus();
    // «Reportar error», siempre a mano en la barra de estado
    auto *bugBtn = new QToolButton;
    bugBtn->setObjectName(QStringLiteral("reportarError"));
    bugBtn->setAutoRaise(true);
    bugBtn->setDefaultAction(commands_->action(QStringLiteral("ayuda.reportarError")));
    bugBtn->setIconSize(QSize(14, 14));
    statusBar()->addPermanentWidget(bugBtn);
    // Navegador flotante (como A1) sobre el visor de Preparar y el de Operaciones
    navPrep_ = new NavigatorPanel(model_, viewArea_);
    navPrep_->setObjectName(QStringLiteral("navegadorPreparar"));
    navOps_ = new NavigatorPanel(model_, opsPage_->viewer()->parentWidget());
    navOps_->setObjectName(QStringLiteral("navegadorOperaciones"));
    viewer_->setFitInsets(QMargins(navPrep_->width() + 20, 0, 0, 50));
    opsPage_->setNavigatorInset(navOps_->width() + 20);
    for (auto *nav : {navPrep_, navOps_}) {
        nav->setMachineName(QString::fromStdString(machine_.name));
        connect(nav, &NavigatorPanel::sectionRequested, this, [this](const QString &key) {
            showTab(TabPrepare);
            if (floatingSection() != key)
                toggleFloatingSection(key);
        });
        connect(nav, &NavigatorPanel::operationRequested, this, [this](int i) {
            showTab(TabOperations);
            opsPage_->selectOperation(i);
        });
        connect(nav, &NavigatorPanel::programRequested, this, [this](int i) {
            gcodePanel_->selectProgram(i);
            refreshNavigatorMarks();
        });
        connect(nav, &NavigatorPanel::itemSelected, this, [this, nav](const QString &key) { navigatorSelected(nav, key); });
    }
    connect(gcodePanel_, &GcodeJobPanel::targetsChanged, this, [this] { refreshNavigatorMarks(); });
    for (auto sig : {&ProjectModel::layersReset, &ProjectModel::documentReset})
        connect(model_, sig, this, [this] {
            viewer_->setHighlight({});
            opsPage_->viewer()->setHighlight({});
        });
    qApp->installEventFilter(this);   // Esc escalonado (handleEscape)
    if (store_->ensureDefault())
        messages_->addMessage(Severity::Info, QString(),
                              QStringLiteral("Se creó el perfil de máquina «Genmitsu 3020-PRO MAX V2» en %1")
                                  .arg(store_->directory()));
    reloadMachines();
    refreshToolSummary();
    updateTitle();
    setExpertMode(QSettings().value(QStringLiteral("interfaz/experto"), true).toBool());
    QTimer::singleShot(4000, this, &MainWindow::checkUpdatesAtStart);
    applyWorkMode(false);
    // Como en A1: sin panel lateral fijo; el navegador abre cada sección en una ventana flotante
    setSidebarCollapsed(true);
    sideStack_->hide();

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("ventana/geometria")).toByteArray());
    // Versión 2: los estados guardados antes (panel de mensajes movible) se ignoran
    restoreState(s.value(QStringLiteral("ventana/estado")).toByteArray(), kWindowStateVersion);
    if (messagesDock_->isFloating() || dockWidgetArea(messagesDock_) != Qt::BottomDockWidgetArea) {
        messagesDock_->setFloating(false);
        addDockWidget(Qt::BottomDockWidgetArea, messagesDock_);
    }
    // El panel de mensajes es el historial: oculto hasta que se pida (Ver → Historial de mensajes)
    messagesDock_->hide();
    // El historial empieza con la ventana ya preparada (lo de arriba no se deshace)
    history_->clear();
    QTimer::singleShot(0, history_, &UndoHistory::clear);
}

MainWindow::~MainWindow()
{
    if (cancel_)
        cancel_->store(true);
    watcher_.waitForFinished();
}

// ---------------------------------------------------------------------------
QWidget *MainWindow::buildTopBar()
{
    // Cinta (rediseño v0.13): barra de aplicación, pestañas y grupos de comandos. Los grupos se
    // rellenan en fillRibbon(), cuando ya están registrados los comandos.
    ribbon_ = new Ribbon(commands_);
    auto *app = ribbon_->appBar();
    appMenuButton_ = new QToolButton;
    appMenuButton_->setObjectName(QStringLiteral("menuAplicacion"));
    appMenuButton_->setText(QStringLiteral("\u2261"));
    appMenuButton_->setToolTip(QStringLiteral("Menú"));
    appMenuButton_->setPopupMode(QToolButton::InstantPopup);
    appMenuButton_->setMenu(new QMenu(appMenuButton_));
    app->addWidget(appMenuButton_);
    quickBar_ = new QHBoxLayout;
    quickBar_->setSpacing(0);
    app->addLayout(quickBar_);
    // Pestañas de proyectos abiertos: nombre y «*» si hay cambios sin guardar
    docs_.resize(1);
    docTabs_ = new QTabBar;
    docTabs_->setObjectName(QStringLiteral("pestanasDocumentos"));
    docTabs_->setDocumentMode(true);
    docTabs_->setMovable(false);
    docTabs_->setExpanding(false);
    docTabs_->setElideMode(Qt::ElideMiddle);
    docTabs_->setDrawBase(false);
    docTabs_->setUsesScrollButtons(true);
    docTabs_->addTab(QStringLiteral("Sin título"));
    connect(docTabs_, &QTabBar::currentChanged, this, [this](int i) {
        if (i >= 0 && i != activeDoc_ && !switchDocument(i)) {
            const QSignalBlocker block(docTabs_);
            docTabs_->setCurrentIndex(activeDoc_);
        }
    });
    // Desde Inicio, un clic en la pestaña de un proyecto abierto (también la actual) vuelve a él
    connect(docTabs_, &QTabBar::tabBarClicked, this, [this](int i) {
        if (i >= 0 && isHomeVisible())
            QTimer::singleShot(0, this, [this] { showWork(); });
    });
    app->addSpacing(12);
    app->addWidget(docTabs_, 0, Qt::AlignBottom);
    auto *addDoc = new QToolButton;
    addDoc->setObjectName(QStringLiteral("nuevaPestana"));
    addDoc->setIcon(icons::icon(QStringLiteral("plus")));
    addDoc->setIconSize(QSize(14, 14));
    addDoc->setProperty("accesoRapido", true);
    addDoc->setToolTip(QStringLiteral("Nuevo proyecto en otra pestaña (Ctrl+N)"));
    addDoc->setAutoRaise(true);
    connect(addDoc, &QToolButton::clicked, this, [this] {
        addDocument();
        showWork();
    });
    app->addWidget(addDoc);
    app->addStretch(1);
    projectLabel_ = new QLabel;   // el nombre ya está en la pestaña; queda para el título de la ventana
    projectLabel_->setObjectName(QStringLiteral("nombreProyecto"));
    projectLabel_->hide();
    // Recuperación de mapas de alturas (solo un icono con su menú)
    {
        auto *rec = new QToolButton;
        rec->setObjectName(QStringLiteral("recuperarMapas"));
        rec->setIcon(icons::icon(QStringLiteral("history"), Qt::white));
        rec->setIconSize(QSize(16, 16));
        rec->setToolTip(QStringLiteral("Recuperar un mapa de alturas"));
        rec->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(rec);
        menu->setObjectName(QStringLiteral("menuRecuperarMapas"));
        rec->setMenu(menu);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] { fillHeightMapRecovery(menu); });
        app->addWidget(rec);
    }
    // Configuración (engrane): actualizaciones, atajos, nivel de detalle y color de acento
    {
        auto *cfg = new QToolButton;
        cfg->setObjectName(QStringLiteral("botonConfiguracion"));
        cfg->setIcon(icons::icon(QStringLiteral("cog"), Qt::white));
        cfg->setIconSize(QSize(16, 16));
        cfg->setToolTip(QStringLiteral("Configuración"));
        cfg->setPopupMode(QToolButton::InstantPopup);
        auto *menu = new QMenu(cfg);
        menu->setObjectName(QStringLiteral("menuConfiguracion"));
        cfg->setMenu(menu);
        connect(menu, &QMenu::aboutToShow, this, [this, menu] {
            menu->clear();
            for (const char *id : {"ayuda.actualizar", "ayuda.atajos", "vista.modoExperto"})
                if (QAction *a = commands_->action(QLatin1String(id)))
                    menu->addAction(a);
            if (auto *acc = findChild<QMenu *>(QStringLiteral("menuAcento")))
                menu->addMenu(acc);
        });
        app->addWidget(cfg);
    }
    // Selector del modo de trabajo, a la izquierda de las pestañas
    modeSelector_ = new QToolButton;
    modeSelector_->setObjectName(QStringLiteral("selectorModo"));
    modeSelector_->setPopupMode(QToolButton::InstantPopup);
    modeSelector_->setToolButtonStyle(Qt::ToolButtonTextOnly);
    modeSelector_->setToolTip(QStringLiteral("Modo de trabajo"));
    modeSelector_->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    ribbon_->leadColumn()->addWidget(modeSelector_);

    const QStringList keys = {QStringLiteral("preparar"), QStringLiteral("operaciones"), QStringLiteral("simular"),
                              QStringLiteral("dispositivo")};
    const QStringList titles = {QStringLiteral("Preparar"), QStringLiteral("Operaciones"), QStringLiteral("Simular"),
                                QStringLiteral("Dispositivo")};
    const QStringList tips = {QStringLiteral("Diseño, máquina, placa y material"), QStringLiteral("Secuencia de fabricación"),
                              QStringLiteral("Simulación del G-code"), QStringLiteral("Control de la CNC y calibración")};
    for (int i = 0; i < titles.size(); ++i) {
        QPushButton *b = ribbon_->addTab(keys[i], titles[i]);
        b->setObjectName(QStringLiteral("pestana%1").arg(i));
        b->setToolTip(QStringLiteral("%1 (Ctrl+%2)").arg(tips[i]).arg(i + 1));
        connect(b, &QPushButton::clicked, this, [this, i] { showTab(static_cast<Tab>(i)); });
        tabButtons_ << b;
    }
    return ribbon_;
}

void MainWindow::fillRibbon()
{
    auto *c = commands_;
    for (const char *id : {"proyecto.guardar", "edicion.deshacer", "edicion.rehacer"}) {
        auto *b = new QToolButton;
        b->setObjectName(QStringLiteral("rapido_") + QLatin1String(id));
        b->setProperty("accesoRapido", true);
        b->setDefaultAction(c->action(QLatin1String(id)));
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(16, 16));
        quickBar_->addWidget(b);
    }
    c->action(QStringLiteral("proyecto.guardar"))->setIcon(icons::icon(QStringLiteral("load")));
    // Inicio: casa junto a las pestañas (a la izquierda de PREPARAR)
    auto *homeBtn = new QToolButton;
    homeBtn->setObjectName(QStringLiteral("inicioPestanas"));
    homeBtn->setDefaultAction(c->action(QStringLiteral("aplicacion.inicio")));
    homeBtn->setToolButtonStyle(Qt::ToolButtonIconOnly);
    homeBtn->setIconSize(QSize(16, 16));
    homeBtn->setProperty("accesoRapido", true);
    // Como en A1: en la barra de la aplicación, justo antes de las pestañas de proyectos
    ribbon_->appBar()->insertWidget(ribbon_->appBar()->indexOf(docTabs_), homeBtn);
    auto *modeMenu = new QMenu(modeSelector_);
    modeMenu->addAction(c->action(QStringLiteral("modo.pcb")));
    modeMenu->addAction(c->action(QStringLiteral("modo.sender")));
    modeSelector_->setMenu(modeMenu);

    auto ids = [c](const QString &tab, const QString &group) { return c->ids(tab, group); };
    const QString P = QStringLiteral("preparar"), O = QStringLiteral("operaciones"), S = QStringLiteral("simular"),
                  D = QStringLiteral("dispositivo");
    // Como en A1: IMPORTAR · CAPAS · MÁQUINA · PLACA · COLOCAR · INSPECCIONAR
    ribbon_->addGroup(P, QStringLiteral("IMPORTAR"),
                      {QStringLiteral("archivos.importar"), QStringLiteral("archivos.importarZip"), QStringLiteral("seccion.programa")},
                      ids(P, QStringLiteral("IMPORTAR")));
    ribbon_->addGroup(P, QStringLiteral("CAPAS"), {QStringLiteral("seccion.capas"), QStringLiteral("seccion.archivos")},
                      ids(P, QStringLiteral("CAPAS")));
    ribbon_->addGroup(P, QStringLiteral("MÁQUINA"), {QStringLiteral("seccion.maquina")}, ids(P, QStringLiteral("MÁQUINA")));
    ribbon_->addGroup(P, QStringLiteral("PLACA"),
                      {QStringLiteral("seccion.placa"), QStringLiteral("seccion.material"), QStringLiteral("seccion.secciones")},
                      ids(P, QStringLiteral("PLACA")));
    ribbon_->addGroup(P, QStringLiteral("COLOCAR"), {QStringLiteral("seccion.colocacion")}, ids(P, QStringLiteral("COLOCAR")));
    ribbon_->addGroup(P, QStringLiteral("INSPECCIONAR"), {QStringLiteral("vista.medir"), QStringLiteral("vista.ajustar")},
                      {QStringLiteral("vista.medir"), QStringLiteral("vista.ajustar"), QStringLiteral("vista.acercar"),
                       QStringLiteral("vista.alejar"), QStringLiteral("vista.superior"), QStringLiteral("vista.inferior"),
                       QStringLiteral("vista.3d")});
    ribbon_->addGroup(O, QStringLiteral("CREAR"),
                      {QStringLiteral("operacion.aislamiento"), QStringLiteral("operacion.vaciado"), QStringLiteral("operacion.perforacion"),
                       QStringLiteral("operacion.contorno"), QStringLiteral("operacion.corteArea"), QStringLiteral("operacion.laser"),
                       QStringLiteral("operacion.fiduciales"), QStringLiteral("operacion.referenciaLaser"), QStringLiteral("operacion.pausa")},
                      ids(O, QStringLiteral("CREAR")));
    ribbon_->addGroup(O, QStringLiteral("HERRAMIENTAS"), {QStringLiteral("herramientas.biblioteca")}, ids(O, QStringLiteral("HERRAMIENTAS")));
    ribbon_->addGroup(O, QStringLiteral("GENERAR"), {QStringLiteral("operaciones.generar")}, ids(O, QStringLiteral("GENERAR")));
    ribbon_->addGroup(O, QStringLiteral("EXPORTAR"), {QStringLiteral("operaciones.exportar")}, ids(O, QStringLiteral("EXPORTAR")));
    ribbon_->addGroup(S, QStringLiteral("REPRODUCIR"), {QStringLiteral("operaciones.simular")}, ids(S, QStringLiteral("REPRODUCIR")));
    ribbon_->addGroup(S, QStringLiteral("EXPORTAR"), {QStringLiteral("operaciones.exportar")});
    // Como en A1: CONEXIÓN · MOVER · CALIBRAR · TRABAJO · CONSOLA
    ribbon_->addGroup(D, QStringLiteral("CONEXIÓN"), {QStringLiteral("dispositivo.conexion"), QStringLiteral("maquina.perfiles")},
                      QStringList{QStringLiteral("dispositivo.conexion"), QStringLiteral("maquina.perfiles")});
    ribbon_->addGroup(D, QStringLiteral("MOVER"),
                      {QStringLiteral("dispositivo.control"), QStringLiteral("maquina.home"), QStringLiteral("maquina.teclasMovimiento")},
                      ids(D, QStringLiteral("MOVER")));
    ribbon_->addGroup(D, QStringLiteral("CALIBRAR"),
                      {QStringLiteral("calibracion.mapa"), QStringLiteral("calibracion.fiduciales"), QStringLiteral("calibracion.bordes")},
                      ids(D, QStringLiteral("CALIBRAR")));
    ribbon_->addGroup(D, QStringLiteral("TRABAJO"), {QStringLiteral("dispositivo.cargarTrabajo"), QStringLiteral("dispositivo.enviar")},
                      ids(D, QStringLiteral("TRABAJO")));
    ribbon_->addGroup(D, QStringLiteral("CONSOLA"), {QStringLiteral("dispositivo.consola")}, ids(D, QStringLiteral("CONSOLA")));
}

QWidget *MainWindow::buildPreparePage()
{
    prepSplit_ = new QSplitter;

    // --- Panel lateral desplegado: tarjetas de ajustes ---------------------------
    auto *expanded = new QWidget;
    auto *ev = new QVBoxLayout(expanded);
    ev->setContentsMargins(0, 0, 0, 0);
    ev->setSpacing(0);
    auto *head = new QWidget;
    head->setObjectName(QStringLiteral("barraLateral"));
    auto *hh = new QHBoxLayout(head);
    hh->setContentsMargins(14, 8, 6, 0);
    auto *ht = new QLabel(QStringLiteral("PROYECTO"));
    ht->setObjectName(QStringLiteral("tituloTarjeta"));
    auto *collapse = new QToolButton;
    collapse->setObjectName(QStringLiteral("contraerPanel"));
    collapse->setIcon(icons::icon(QStringLiteral("collapse")));
    collapse->setToolTip(QStringLiteral("Contraer el panel: las secciones se abren en ventanas flotantes"));
    collapse->setAutoRaise(true);
    hh->addWidget(ht, 1);
    hh->addWidget(collapse);
    ev->addWidget(head);
    connect(collapse, &QToolButton::clicked, this, [this] { setSidebarCollapsed(true); });

    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("barraLateral"));
    sideLayout_ = new QVBoxLayout(side);
    sideLayout_->setContentsMargins(10, 0, 10, 10);
    sideLayout_->setSpacing(2);

    auto *gMachine = new QGroupBox(QStringLiteral("Máquina"));
    auto *ml = new QVBoxLayout(gMachine);
    machineCombo_ = new QComboBox;
    machineCombo_->setObjectName(QStringLiteral("maquinaActiva"));
    machineSummary_ = new QLabel;
    machineSummary_->setWordWrap(true);
    machineSummary_->setTextFormat(Qt::RichText);
    auto *bMachines = new QPushButton(icons::icon(QStringLiteral("cog")), QStringLiteral("Gestionar máquinas…"));
    ml->addWidget(machineCombo_);
    ml->addWidget(machineSummary_);
    ml->addWidget(bMachines);
    connect(bMachines, &QPushButton::clicked, this, &MainWindow::openMachineDialog);
    connect(machineCombo_, &QComboBox::activated, this,
            [this](int i) { setActiveMachine(machineCombo_->itemText(i)); });

    auto *gLayers = new QGroupBox(QStringLiteral("Capas del proyecto"));
    auto *ll = new QVBoxLayout(gLayers);
    ll->addWidget(layerPanel_);
    auto *ib = new QHBoxLayout;
    auto *bImport = new QPushButton(icons::icon(QStringLiteral("plus"), Qt::white), QStringLiteral("Importar"));
    bImport->setObjectName(QStringLiteral("importarArchivos"));
    bImport->setToolTip(QStringLiteral("Importar archivos Gerber y Excellon (también puede arrastrarlos a la ventana)"));
    theme::setRole(bImport, theme::Role::Primary);
    auto *bZip = new QPushButton(icons::icon(QStringLiteral("folder")), QStringLiteral("ZIP"));
    bZip->setToolTip(QStringLiteral("Importar un ZIP de fabricación"));
    ib->addWidget(bImport, 2);
    ib->addWidget(bZip, 1);
    ll->addLayout(ib);
    connect(bImport, &QPushButton::clicked, this, &MainWindow::chooseFiles);
    connect(bZip, &QPushButton::clicked, this, &MainWindow::chooseZip);

    theme::markExpert(transformPanel_);

    auto *gFiles = new QGroupBox(QStringLiteral("Archivos importados"));
    theme::markExpert(gFiles);
    auto *fl = new QVBoxLayout(gFiles);
    fileTable_ = new QTableWidget(0, 6);
    fileTable_->setObjectName(QStringLiteral("tablaArchivos"));
    fileTable_->setHorizontalHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Formato"),
                                           QStringLiteral("Función"), QStringLiteral("Detección"),
                                           QStringLiteral("Avisos"), QStringLiteral("Errores")});
    auto *fh = fileTable_->horizontalHeader();
    fh->setSectionResizeMode(QHeaderView::ResizeToContents);
    fh->setSectionResizeMode(0, QHeaderView::Interactive);
    fileTable_->setColumnWidth(0, 170);
    fileTable_->setWordWrap(false);
    fileTable_->setMinimumHeight(150);
    fileTable_->verticalHeader()->setVisible(false);
    fileTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fileTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fl->addWidget(fileTable_, 1);
    auto *fb = new QHBoxLayout;
    auto *bRemove = new QPushButton(icons::icon(QStringLiteral("x")), QStringLiteral("Quitar"));
    bRemove->setToolTip(QStringLiteral("Quitar el archivo seleccionado"));
    auto *bClear = new QPushButton(icons::icon(QStringLiteral("trash"), QColor(192, 57, 43)), QStringLiteral("Quitar todo"));
    theme::setRole(bClear, theme::Role::Danger);
    fb->addWidget(bRemove);
    fb->addWidget(bClear);
    fl->addLayout(fb);
    connect(bRemove, &QPushButton::clicked, this, [this] {
        const int r = fileTable_->currentRow();
        if (r >= 0)
            model_->removeLayer(r);
    });
    connect(bClear, &QPushButton::clicked, this, [this] {
        if (model_->count() && QMessageBox::question(this, QStringLiteral("Quitar todo"),
                                                     QStringLiteral("¿Quitar todas las capas del proyecto?"))
                                   == QMessageBox::Yes)
            model_->clear();
    });

    sections_ = {
        {QStringLiteral("maquina"), QStringLiteral("Máquina"), QStringLiteral("machine"), QStringLiteral("Máquina"), gMachine,
         kBothModes},
        {QStringLiteral("material"), QStringLiteral("Material base"), QStringLiteral("board"), QStringLiteral("Material"),
         materialPanel_, kStandardMode},
        {QStringLiteral("programa"), QStringLiteral("Programa G-code"), QStringLiteral("code"), QStringLiteral("G-code"),
         gcodePanel_, kStandardMode},
        {QStringLiteral("secciones"), QStringLiteral("Placa por secciones"), QStringLiteral("grid"), QStringLiteral("Secciones"),
         sectionPanel_, kStandardMode},
        {QStringLiteral("placa"), QStringLiteral("Placa y material"), QStringLiteral("board"), QStringLiteral("Placa"),
         boardPanel_, kPcbMode},
        {QStringLiteral("capas"), QStringLiteral("Capas del proyecto"), QStringLiteral("layers"), QStringLiteral("Capas"),
         gLayers, kPcbMode},
        {QStringLiteral("colocacion"), QStringLiteral("Colocación del diseño"), QStringLiteral("move"),
         QStringLiteral("Colocar"), transformPanel_, kPcbMode},
        {QStringLiteral("archivos"), QStringLiteral("Archivos importados"), QStringLiteral("file"), QStringLiteral("Archivos"),
         gFiles, kPcbMode},
    };
    for (const auto &sec : sections_)
        sideLayout_->addWidget(sec.widget);
    sideLayout_->addStretch(1);
    scroll->setWidget(side);
    ev->addWidget(scroll, 1);

    sideStack_ = new QStackedWidget;
    sideStack_->setObjectName(QStringLiteral("panelLateral"));
    sideStack_->addWidget(expanded);
    sideStack_->addWidget(buildRail());
    sideStack_->setMinimumWidth(420);

    prepSplit_->addWidget(sideStack_);
    prepSplit_->addWidget(buildViewerPane());
    prepSplit_->setStretchFactor(1, 1);
    prepSplit_->setCollapsible(0, false);
    prepSplit_->setSizes({430, 1000});
    return prepSplit_;
}

QWidget *MainWindow::buildRail()
{
    auto *rail = new QWidget;
    rail->setObjectName(QStringLiteral("rielLateral"));
    rail->setAttribute(Qt::WA_StyledBackground, true);
    auto *v = new QVBoxLayout(rail);
    v->setContentsMargins(6, 10, 6, 10);
    v->setSpacing(4);
    auto make = [rail, v](const QString &icon, const QString &text, const QString &name) {
        auto *b = new QToolButton(rail);
        b->setObjectName(name);
        b->setProperty("riel", true);
        b->setIcon(icons::icon(icon, QColor(0xD5, 0xDC, 0xE7)));
        b->setIconSize(QSize(20, 20));
        b->setText(text);
        b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        b->setCursor(Qt::PointingHandCursor);
        v->addWidget(b, 0, Qt::AlignHCenter);
        return b;
    };
    auto *imp = make(QStringLiteral("plus"), QStringLiteral("Importar"), QStringLiteral("rielImportar"));
    railImport_ = imp;
    imp->setToolTip(QStringLiteral("Importar archivos de fabricación"));
    connect(imp, &QToolButton::clicked, this, &MainWindow::chooseFiles);
    for (int i = 0; i < sections_.size(); ++i) {
        auto &sec = sections_[i];
        auto *b = make(sec.icon, sec.shortName, QStringLiteral("riel_%1").arg(sec.key));
        b->setCheckable(true);
        b->setToolTip(sec.title);
        if (theme::isExpertOnly(sec.widget))
            theme::markExpert(b);
        const QString key = sec.key;
        connect(b, &QToolButton::clicked, this, [this, key] { toggleFloatingSection(key); });
        sec.railButton = b;
    }
    v->addStretch(1);
    auto *expand = make(QStringLiteral("expand"), QStringLiteral("Panel"), QStringLiteral("desplegarPanel"));
    expand->setToolTip(QStringLiteral("Desplegar el panel lateral"));
    connect(expand, &QToolButton::clicked, this, [this] { setSidebarCollapsed(false); });
    return rail;
}

QWidget *MainWindow::buildViewerPane()
{
    auto *viewBox = new QWidget;
    auto *vl = new QVBoxLayout(viewBox);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(0);

    // --- Barra de vista estándar (kit/ViewBar): cara, herramientas, «⋯» y coordenadas ---
    viewBar_ = new ViewBar(true);
    auto *viewGrp = new QActionGroup(this);
    actViewTop_ = new QAction(icons::icon(QStringLiteral("vista_sup")), QStringLiteral("Cara superior"), this);
    actViewBottom_ = new QAction(icons::icon(QStringLiteral("vista_inf")), QStringLiteral("Cara inferior (espejada)"), this);
    actView3D_ = new QAction(icons::icon(QStringLiteral("cube")), QStringLiteral("3D"), this);
    for (auto *a : {actViewTop_, actViewBottom_, actView3D_}) {
        a->setCheckable(true);
        viewGrp->addAction(a);
    }
    actViewTop_->setChecked(true);
    commands_->adopt(actViewTop_, {QStringLiteral("vista.superior"), QStringLiteral("Cara superior"), QStringLiteral("vista_sup"),
                                   QKeySequence(Qt::ALT | Qt::Key_1), QStringLiteral("global"), QStringLiteral("VISTA")});
    commands_->adopt(actViewBottom_, {QStringLiteral("vista.inferior"), QStringLiteral("Cara inferior (espejada)"),
                                      QStringLiteral("vista_inf"), QKeySequence(Qt::ALT | Qt::Key_2), QStringLiteral("global"),
                                      QStringLiteral("VISTA")});
    commands_->adopt(actView3D_, {QStringLiteral("vista.3d"), QStringLiteral("3D"), QStringLiteral("cube"),
                                  QKeySequence(Qt::ALT | Qt::Key_3), QStringLiteral("global"), QStringLiteral("VISTA")});
    connect(actViewTop_, &QAction::triggered, this, [this] { setView(View::Top); });
    connect(actViewBottom_, &QAction::triggered, this, [this] { setView(View::Bottom); });
    connect(actView3D_, &QAction::triggered, this, [this] { setView(View::ThreeD); });
    viewBar_->setViewTip(ViewBar::Top, commands_->action(QStringLiteral("vista.superior"))->toolTip());
    viewBar_->setViewTip(ViewBar::Bottom, commands_->action(QStringLiteral("vista.inferior"))->toolTip());
    viewBar_->setViewTip(ViewBar::ThreeD, commands_->action(QStringLiteral("vista.3d"))->toolTip());
    connect(viewBar_, &ViewBar::viewRequested, this, [this](int v) {
        setView(v == ViewBar::ThreeD ? View::ThreeD : v == ViewBar::Bottom ? View::Bottom : View::Top);
    });

    auto *actFit = new QAction(icons::icon(QStringLiteral("fit")), QStringLiteral("Ajustar a la vista"), this);
    commands_->adopt(actFit, {QStringLiteral("vista.ajustar"), QStringLiteral("Ajustar a la vista"), QStringLiteral("fit"),
                              QKeySequence(Qt::Key_F), QStringLiteral("global"), QStringLiteral("VISTA")});
    auto *grp = new QActionGroup(this);
    auto *actPan = new QAction(icons::icon(QStringLiteral("hand")), QStringLiteral("Desplazar"), this);
    actPan->setObjectName(QStringLiteral("desplazar"));
    actPan->setToolTip(QStringLiteral("Desplazar\nArrastrar con el botón izquierdo o central; rueda para acercar"));
    actPan->setCheckable(true);
    auto *actMeasure = new QAction(icons::icon(QStringLiteral("ruler")), QStringLiteral("Medir"), this);
    actMeasure->setCheckable(true);
    commands_->adopt(actMeasure, {QStringLiteral("vista.medir"), QStringLiteral("Medir"), QStringLiteral("ruler"),
                                  QKeySequence(Qt::Key_M), QStringLiteral("preparar"), QStringLiteral("INSPECCIONAR"),
                                  QStringLiteral("Clic en el inicio y en el final; Esc para borrar"), true});
    grp->addAction(actPan);
    grp->addAction(actMeasure);
    actPan->setChecked(true);
    viewBar_->addTool(actFit);
    viewBar_->addTool(actPan);
    viewBar_->addTool(actMeasure);
    // Lo secundario, en «⋯»
    auto *actGrid = new QAction(icons::icon(QStringLiteral("grid")), QStringLiteral("Rejilla"), this);
    actGrid->setCheckable(true);
    actGrid->setChecked(true);
    auto *actArea = new QAction(icons::icon(QStringLiteral("machine")), QStringLiteral("Área de máquina"), this);
    actArea->setCheckable(true);
    actArea->setChecked(true);
    viewBar_->moreMenu()->addAction(actGrid);
    viewBar_->moreMenu()->addAction(actArea);
    toolbarCoords_ = viewBar_->coordinatesLabel();

    // --- Visor, con sitio para la ventana flotante -----------------------------------
    viewArea_ = new QWidget;
    auto *al = new QVBoxLayout(viewArea_);
    al->setContentsMargins(0, 0, 0, 0);
    viewStack_ = new QStackedWidget;
    viewStack_->addWidget(viewer_);
    viewStack_->addWidget(viewer3d_);
    al->addWidget(viewStack_);
    vl->addWidget(viewArea_, 1);
    viewBar_->floatOver(viewArea_);   // píldora flotante abajo al centro, como en A1
    floatPanel_ = new FloatingPanel(QString(), QString(), false, viewArea_);
    floatPanel_->resize(400, 420);
    floatPanel_->setAcceptButton(true);
    floatPanel_->hide();
    connect(floatPanel_, &FloatingPanel::closed, this, &MainWindow::returnFloatingSection);
    actions2D_ = {actPan, actMeasure, actGrid, actArea};

    connect(actFit, &QAction::triggered, this, [this] {
        if (viewStack_->currentWidget() == viewer3d_)
            viewer3d_->viewIsometric();
        else
            viewer_->fitToContent();
    });
    connect(actPan, &QAction::triggered, this, [this] { viewer_->setTool(PcbViewer::Tool::Pan); });
    connect(actMeasure, &QAction::triggered, this, [this] { viewer_->setTool(PcbViewer::Tool::Measure); });
    connect(actGrid, &QAction::toggled, viewer_, &PcbViewer::setShowGrid);
    connect(actArea, &QAction::toggled, viewer_, &PcbViewer::setShowMachineArea);
    connect(viewer_, &PcbViewer::cursorMoved, this, [this](const QPointF &w) {
        viewBar_->setCoordinates(w);
    });
    return viewBox;
}

bool MainWindow::isSidebarCollapsed() const
{
    return sideStack_ && sideStack_->currentIndex() == 1;
}

void MainWindow::setSidebarCollapsed(bool collapsed)
{
    if (collapsed == isSidebarCollapsed())
        return;
    if (!collapsed)
        returnFloatingSection();
    sideStack_->setCurrentIndex(collapsed ? 1 : 0);
    if (collapsed) {
        sideStack_->setMinimumWidth(78);
        sideStack_->setMaximumWidth(78);
        prepSplit_->setSizes({78, std::max(400, prepSplit_->width() - 78)});
    } else {
        sideStack_->setMaximumWidth(QWIDGETSIZE_MAX);
        sideStack_->setMinimumWidth(420);
        prepSplit_->setSizes({430, std::max(400, prepSplit_->width() - 430)});
    }
    QSettings().setValue(QStringLiteral("interfaz/panelContraido"), collapsed);
}

QString MainWindow::floatingSection() const
{
    return floating_ >= 0 && floatPanel_->isVisible() ? sections_[floating_].key : QString();
}

void MainWindow::returnFloatingSection()
{
    if (floating_ < 0)
        return;
    auto &sec = sections_[floating_];
    QWidget *w = floatPanel_->takeContent();
    if (w) {
        if (auto *g = qobject_cast<QGroupBox *>(w); g && g->property("tituloOriginal").isValid())
            g->setTitle(g->property("tituloOriginal").toString());
        sideLayout_->insertWidget(floating_, w);
        const int bit = model_->isStandardMode() ? kStandardMode : kPcbMode;
        w->setVisible((sec.modes & bit) && (expert_ || !theme::isExpertOnly(w)));
    }
    if (sec.railButton)
        sec.railButton->setChecked(false);
    floating_ = -1;
    floatPanel_->hide();
    refreshNavigatorMarks();
}

void MainWindow::toggleFloatingSection(const QString &key)
{
    int idx = -1;
    for (int i = 0; i < sections_.size(); ++i)
        if (sections_[i].key == key)
            idx = i;
    if (idx < 0)
        return;
    const bool same = idx == floating_;
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("seccion_flotante")},
                                        {QStringLiteral("seccion"), key},
                                        {QStringLiteral("activo"), !same}});
    returnFloatingSection();
    if (same)
        return;
    if (!isSidebarCollapsed())
        setSidebarCollapsed(true);
    auto &sec = sections_[idx];
    // «Placa por secciones» se abre para cortar por secciones: la casilla ya viene marcada
    if (sec.widget == sectionPanel_ && !model_->sectionPlan().enabled)
        sectionPanel_->setEnabledPlan(true);
    sideLayout_->removeWidget(sec.widget);
    sec.widget->setVisible(true);
    if (auto *g = qobject_cast<QGroupBox *>(sec.widget)) {
        // El título ya está en la cabecera de la ventana
        g->setProperty("tituloOriginal", g->title());
        g->setTitle(QString());
    }
    floating_ = idx;
    floatPanel_->setTitle(sec.title, sec.icon);
    floatPanel_->setContent(sec.widget);
    const int want = std::max(400, sec.widget->sizeHint().width() + 34);
    const int wantH = sec.widget->sizeHint().height() + 115;   // cabecera y pie con «Aceptar»
    floatPanel_->resize(std::min(want, viewArea_->width() - 24), std::min(wantH, viewArea_->height() - 24));
    floatPanel_->placeAt(Qt::TopRightCorner);   // a la izquierda está el navegador
    floatPanel_->show();
    floatPanel_->raise();
    if (sec.railButton)
        sec.railButton->setChecked(true);
    refreshNavigatorMarks();
}

void MainWindow::navigatorSelected(NavigatorPanel *nav, const QString &key)
{
    // Un clic en el navegador solo resalta en el visor lo que se ve (capa, placa, material,
    // programa); la ventana se abre con doble clic
    PcbViewer *v = nav == navOps_ ? opsPage_->viewer() : viewer_;
    QList<QRectF> rects;
    int layer = -1;
    const auto &b = model_->board();
    if (key.startsWith(QLatin1String("capa_"))) {
        layer = key.mid(5).toInt();
        const QRectF r = model_->placedBounds(layer);
        if (r.isValid())
            rects << r;
    } else if (key == QLatin1String("placa")) {
        const QRectF r = b.stockDefined ? QRectF(b.stockOrigin.x, b.stockOrigin.y, b.stockWidth, b.stockHeight)
                                        : model_->designBounds();
        if (r.isValid())
            rects << r;
    } else if (key == QLatin1String("material")) {
        const auto &m = model_->material();
        rects << QRectF(0, 0, m.width, m.height);
    } else if (key.startsWith(QLatin1String("programa_"))) {
        const QRectF r = v->programBounds(key.mid(9).toInt());
        if (r.isValid())
            rects << r;
    } else if (key == QLatin1String("programa")) {
        for (int i = 0; i < model_->gcodePrograms().size(); ++i)
            if (const QRectF r = v->programBounds(i); r.isValid())
                rects << r;
    } else if (key.startsWith(QLatin1String("operacion_")) && nav == navOps_) {
        opsPage_->selectOperation(key.mid(10).toInt(), false);
    }
    v->setHighlight(rects, layer);
}

void MainWindow::refreshNavigatorMarks()
{
    // En naranja: la sección abierta a la derecha y, en «Programas G-code», los programas
    // elegidos en su tabla (el elegido, su grupo o todos, según la colocación)
    QStringList marks;
    const QString sec = floatingSection();
    if (!sec.isEmpty())
        marks << sec;
    QList<QRectF> rects;
    if (sec == QLatin1String("programa"))
        for (int i : gcodePanel_->affectedPrograms()) {
            marks << QStringLiteral("programa_%1").arg(i);
            if (const QRectF r = viewer_->programBounds(i); r.isValid())
                rects << r;
        }
    if (navPrep_)
        navPrep_->setMarked(marks);
    if (sec == QLatin1String("programa")) {
        viewer_->setHighlight(rects);
        programHighlight_ = true;
    } else if (programHighlight_) {
        viewer_->setHighlight({});
        programHighlight_ = false;
    }
}

bool MainWindow::handleEscape()
{
    const Tab t = currentTab();
    PcbViewer *v = t == TabPrepare ? viewer_ : t == TabOperations ? opsPage_->viewer() : nullptr;
    // 1) Lo que esté a medias: una medición, colocar fiduciales…
    if (v && v->cancelAction())
        return true;
    // 2) La herramienta (p. ej. «Medir») se deja: vuelve a «Desplazar»
    if (v && v->tool() != PcbViewer::Tool::Pan) {
        if (QAction *pan = v == viewer_ ? findChild<QAction *>(QStringLiteral("desplazar")) : nullptr) {
            pan->setChecked(true);
            pan->trigger();
        }
        v->setTool(PcbViewer::Tool::Pan);
        return true;
    }
    // 3) Lo resaltado y la ventana flotante de la derecha
    if (v && !v->highlight().isEmpty() && floatingSection().isEmpty()) {
        v->setHighlight({});
        return true;
    }
    if (t == TabPrepare && !floatingSection().isEmpty()) {
        returnFloatingSection();
        return true;
    }
    if (t == TabOperations && opsPage_->closeOperationWindow())
        return true;
    if (t == TabCnc && cncPage_->machinesWindow()->isVisible()) {
        cncPage_->machinesWindow()->hide();
        return true;
    }
    return false;
}

bool MainWindow::eventFilter(QObject *o, QEvent *e)
{
    if (e->type() == QEvent::KeyPress && e != lastEscape_ && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape
        && static_cast<QKeyEvent *>(e)->modifiers() == Qt::NoModifier && o->isWidgetType()) {
        // El mismo QKeyEvent llega primero a la QWindow nativa (no es un QWidget) y después al
        // widget con el foco y a cada uno de sus padres: se atiende una vez, y solo cuando ya va
        // por los widgets. Antes se marcaba en el paso por la QWindow y el de los widgets se
        // ignoraba, así que Esc no cerraba nada en la aplicación real.
        lastEscape_ = e;
        QTimer::singleShot(0, this, [this] { lastEscape_ = nullptr; });
        auto *w = static_cast<QWidget *>(o);
        if (w->window() == this && !QApplication::activePopupWidget() && !QApplication::activeModalWidget()
            && handleEscape())
            return true;
    }
    return QMainWindow::eventFilter(o, e);
}

QWidget *MainWindow::buildPlaceholder(const QString &title, const QString &stage, const QString &body)
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(40, 40, 40, 40);
    auto *t = new QLabel(QStringLiteral("<h2>%1</h2><p style='color:gray'>Pendiente — %2</p>").arg(title, stage));
    l->addWidget(t);
    auto *b = note(body);
    b->setMaximumWidth(760);
    l->addWidget(b);
    l->addStretch();
    return w;
}

void MainWindow::editFiducials()
{
    // Operación «Agujeros fiduciales» (se crea, al principio de la secuencia, si no hay)
    auto find = [this] {
        for (int i = 0; i < model_->operationCount(); ++i)
            if (model_->operation(i).spec.type == cam::OperationType::Fiducials)
                return i;
        return -1;
    };
    int i = find();
    if (i < 0) {
        if (auto *cal = calibrationPage())
            cal->addFiducialOperation();
        i = find();
    }
    showTab(TabOperations);
    if (i >= 0)
        opsPage_->selectOperation(i);
}

CalibrationPage *MainWindow::calibrationPage() const
{
    return cncPage_ ? cncPage_->calibration() : nullptr;
}

void MainWindow::registerCommands()
{
    using K = QKeySequence;
    auto *c = commands_;
    const QString g = QStringLiteral("global");
    // Proyecto y archivos
    c->add({QStringLiteral("proyecto.nuevo"), QStringLiteral("Nuevo proyecto"), QStringLiteral("plus"), K(K::New), g, QStringLiteral("PROYECTO")},
           [this] { newProject(); });
    c->add({QStringLiteral("proyecto.abrir"), QStringLiteral("Abrir proyecto"), QStringLiteral("folder"), K(K::Open), g, QStringLiteral("PROYECTO")},
           [this] { chooseOpenProject(); });
    c->add({QStringLiteral("proyecto.guardar"), QStringLiteral("Guardar proyecto"), QString(), K(K::Save), g, QStringLiteral("PROYECTO")},
           [this] { save(); });
    c->add({QStringLiteral("proyecto.guardarComo"), QStringLiteral("Guardar proyecto como"), QString(), K(K::SaveAs), g, QStringLiteral("PROYECTO")},
           [this] { saveAs(); });
    actImport_ = c->add({QStringLiteral("archivos.importar"), QStringLiteral("Importar archivos de fabricación"), QStringLiteral("load"),
                         K(Qt::CTRL | Qt::Key_I), QStringLiteral("preparar"), QStringLiteral("IMPORTAR")},
                        [this] { chooseFiles(); });
    actImportZip_ = c->add({QStringLiteral("archivos.importarZip"), QStringLiteral("Importar ZIP"), QString(), K(),
                            QStringLiteral("preparar"), QStringLiteral("IMPORTAR")},
                           [this] { chooseZip(); });
    c->add({QStringLiteral("archivos.recargarGcode"), QStringLiteral("Recargar G-code"), QStringLiteral("refresh"), K(Qt::CTRL | Qt::Key_R),
            QStringLiteral("preparar"), QStringLiteral("IMPORTAR")},
           [this] { reloadGcodeInteractive(); });
    c->add({QStringLiteral("archivos.quitarCapas"), QStringLiteral("Quitar todas las capas"), QStringLiteral("trash"), K(),
            QStringLiteral("preparar"), QStringLiteral("IMPORTAR")},
           [this] { model_->clear(); });
    c->add({QStringLiteral("aplicacion.salir"), QStringLiteral("Salir"), QString(), K(K::Quit), g, QStringLiteral("PROYECTO")},
           [this] { close(); });
    c->add({QStringLiteral("aplicacion.inicio"), QStringLiteral("Inicio"), QStringLiteral("home"), K(Qt::ALT | Qt::Key_Home), g,
            QStringLiteral("PROYECTO"), QStringLiteral("Proyectos recientes y creación rápida")},
           [this] { isHomeVisible() ? showWork() : showHome(); });
    // Edición (Ctrl+Z en un campo de texto con el foco deshace lo escrito en ese campo: Qt le da prioridad)
    actUndo_ = c->add({QStringLiteral("edicion.deshacer"), QStringLiteral("Deshacer"), QStringLiteral("prev"), K(K::Undo), g, QStringLiteral("EDICION")},
                      [this] { history_->undo(); });
    actRedo_ = c->add({QStringLiteral("edicion.rehacer"), QStringLiteral("Rehacer"), QStringLiteral("next"), K(Qt::CTRL | Qt::Key_Y), g,
                       QStringLiteral("EDICION")},
                      [this] { history_->redo(); });
    if (c->shortcut(QStringLiteral("edicion.rehacer")) == K(Qt::CTRL | Qt::Key_Y))
        actRedo_->setShortcuts({K(Qt::CTRL | Qt::Key_Y), K(Qt::CTRL | Qt::SHIFT | Qt::Key_Z)});
    // Vista
    c->add({QStringLiteral("vista.acercar"), QStringLiteral("Acercar"), QString(), K(K::ZoomIn), g, QStringLiteral("VISTA")},
           [this] { viewer_->zoomBy(1.25); });
    c->add({QStringLiteral("vista.alejar"), QStringLiteral("Alejar"), QString(), K(K::ZoomOut), g, QStringLiteral("VISTA")},
           [this] { viewer_->zoomBy(1 / 1.25); });
    // Pestañas
    static const char *tabIds[] = {"preparar", "operaciones", "simular", "dispositivo"};
    for (int i = 0; i < tabButtons_.size() && i < 4; ++i)
        c->add({QStringLiteral("pestana.") + QLatin1String(tabIds[i]), tabButtons_[i]->text(), QString(),
                K(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), g, QStringLiteral("PESTANAS")},
               [this, i] {
                   // En el modo Sender G-code la pestaña Operaciones está oculta: no se entra en
                   // ella (sus comandos están desactivados y confundía); se avisa por qué.
                   if (i == TabOperations && model_->isStandardMode()) {
                       notifications_->notify(Severity::Info, QStringLiteral("Operaciones"),
                                              QStringLiteral("La pestaña Operaciones no se usa en el modo Sender G-code. "
                                                             "Cambie a Fresado PCB para crear operaciones."));
                       return;
                   }
                   showTab(static_cast<Tab>(i));
               });
    // Operaciones: crear (una letra; en un campo de texto la letra se escribe, no lanza el comando)
    using T = cam::OperationType;
    struct Op { const char *id; const char *name; const char *icon; int key; T type; };
    const Op ops[] = {
        {"aislamiento", "Aislamiento", "iso", Qt::Key_A, T::Isolation},
        {"vaciado", "Vaciado", "clear", Qt::Key_V, T::Clearing},
        {"perforacion", "Perforación", "drill", Qt::Key_P, T::Drilling},
        {"contorno", "Contorno", "contour", Qt::Key_C, T::Contour},
        {"corteArea", "Corte del área de trabajo", "board", Qt::Key_X, T::WorkAreaCut},
        {"laser", "Exposición láser", "laser", Qt::Key_L, T::LaserExpose},
        {"fiduciales", "Agujeros fiduciales", "fiducial", 0, T::Fiducials},
        {"referenciaLaser", "Agujero de referencia del láser", "target", 0, T::LaserRefHole},
    };
    for (const Op &o : ops) {
        const T type = o.type;
        c->add({QStringLiteral("operacion.") + QLatin1String(o.id), QString::fromUtf8(o.name), QLatin1String(o.icon),
                o.key ? K(o.key) : K(), QStringLiteral("operaciones"), QStringLiteral("CREAR")},
               [this, type] {
                   if (model_->isStandardMode())
                       return;
                   showTab(TabOperations);
                   opsPage_->addOperation(type);
               });
    }
    c->add({QStringLiteral("operacion.pausa"), QStringLiteral("Pausa"), QStringLiteral("pause"), K(Qt::Key_U), QStringLiteral("operaciones"),
            QStringLiteral("CREAR")},
           [this] {
               if (model_->isStandardMode())
                   return;
               showTab(TabOperations);
               opsPage_->addPause();
           });
    c->add({QStringLiteral("operaciones.generar"), QStringLiteral("Generar trayectorias"), QStringLiteral("play"), K(Qt::CTRL | Qt::Key_G),
            QStringLiteral("operaciones"), QStringLiteral("GENERAR"), QStringLiteral("Genera todas las operaciones activas de la secuencia")},
           [this] {
               if (!model_->isStandardMode())
                   opsPage_->generateAll();
           });
    c->add({QStringLiteral("operaciones.exportar"), QStringLiteral("Exportar G-code"), QStringLiteral("export"), K(Qt::CTRL | Qt::Key_E),
            QStringLiteral("operaciones"), QStringLiteral("EXPORTAR")},
           [this] {
               if (!model_->isStandardMode())
                   opsPage_->exportGcode();
           });
    c->add({QStringLiteral("operaciones.simular"), QStringLiteral("Simular"), QStringLiteral("play"), K(Qt::Key_F5),
            QStringLiteral("simular"), QStringLiteral("REPRODUCIR")},
           [this] {
               // Ya en «Simular» con un trabajo cargado: el botón (y F5) reproduce o pausa sin
               // recargar, para no perder la posición de la simulación.
               if (currentTab() == TabSimulation && simPage_->fileCount() > 0) {
                   simPage_->togglePlay();
                   return;
               }
               if (model_->isStandardMode())
                   refreshStandardJob();
               else
                   opsPage_->simulate();
               showTab(TabSimulation);
               simPage_->play();
           });
    c->add({QStringLiteral("dispositivo.enviar"), QStringLiteral("Enviar a la CNC"), QStringLiteral("send"), K(Qt::CTRL | Qt::Key_Return),
            QStringLiteral("dispositivo"), QStringLiteral("TRABAJO")},
           [this] { openSendDialog(); });
    // Herramientas, máquina y ayuda
    c->add({QStringLiteral("herramientas.biblioteca"), QStringLiteral("Biblioteca de herramientas"), QStringLiteral("tool"), K(Qt::Key_T),
            QStringLiteral("operaciones"), QStringLiteral("HERRAMIENTAS")},
           [this] { openToolLibrary(); });
    c->add({QStringLiteral("maquina.perfiles"), QStringLiteral("Perfiles de máquina"), QStringLiteral("machine"), K(),
            QStringLiteral("preparar"), QStringLiteral("MÁQUINA")},
           [this] { openMachineDialog(); });
    // Dispositivo: trabajo, mover, calibrar (abren la pestaña y el panel interno que toca)
    c->add({QStringLiteral("dispositivo.cargarTrabajo"), QStringLiteral("Cargar el trabajo"), QStringLiteral("load"), K(Qt::CTRL | Qt::Key_L),
            QStringLiteral("dispositivo"), QStringLiteral("TRABAJO"), QStringLiteral("Genera el trabajo de la secuencia con las correcciones y lo carga")},
           [this] {
               showTab(TabCnc);
               cncPage_->loadProjectJob();
           });
    c->add({QStringLiteral("maquina.home"), QStringLiteral("Home de la máquina"), QStringLiteral("homing"), K(Qt::CTRL | Qt::Key_H),
            QStringLiteral("dispositivo"), QStringLiteral("MOVER"), QStringLiteral("Ciclo de home ($H) con los finales de carrera")},
           [this] {
               showTab(TabCnc);
               cncPage_->homeMachine();
           });
    c->add({QStringLiteral("maquina.husillo"), QStringLiteral("Husillo / láser"), QStringLiteral("bolt"), K(),
            QStringLiteral("dispositivo"), QStringLiteral("MOVER"), QStringLiteral("Encender o apagar a mano")},
           [this] {
               showTab(TabCnc);
               cncPage_->toggleSpindle();
           });
    const struct { const char *id, *name, *icon, *tabs, *group; } panels[] = {
        {"calibracion.mapa", "Mapa de alturas", "grid", "Calibración|Mapa de alturas", "CALIBRAR"},
        {"calibracion.fiduciales", "Fiduciales", "fiducial", "Calibración|Fiduciales", "CALIBRAR"},
        {"calibracion.bordes", "Bordes", "probe", "Calibración|Bordes", "CALIBRAR"},
        {"dispositivo.correcciones", "Correcciones", "sliders", "Correcciones", "CALIBRAR"},
        {"dispositivo.consola", "Consola", "term", "Consola", "CONSOLA"},
        {"dispositivo.programa", "Programa", "code", "Programa", "TRABAJO"},
    };
    for (const auto &pd : panels) {
        const QStringList tabs = QString::fromUtf8(pd.tabs).split(QLatin1Char('|'));
        c->add({QString::fromLatin1(pd.id), QString::fromUtf8(pd.name), QString::fromLatin1(pd.icon), K(), QStringLiteral("dispositivo"),
                QString::fromUtf8(pd.group)},
               [this, tabs] {
                   showTab(TabCnc);
                   showInnerTabs(cncPage_, tabs);
                   cncPage_->setPanelCollapsed(false);   // el panel de abajo empieza plegado
               });
    }
    c->add({QStringLiteral("dispositivo.conexion"), QStringLiteral("Máquinas y conexión"), QStringLiteral("plug"), K(),
            QStringLiteral("dispositivo"), QStringLiteral("CONEXIÓN")},
           [this] {
               showTab(TabCnc);
               cncPage_->showMachinesWindow();
           });
    c->add({QStringLiteral("dispositivo.control"), QStringLiteral("Control"), QStringLiteral("target"), K(),
            QStringLiteral("dispositivo"), QStringLiteral("MOVER"), QStringLiteral("Estado, posición y movimiento a mano")},
           [this] {
               showTab(TabCnc);
               cncPage_->showControlWindow();
           });
    c->add({QStringLiteral("maquina.teclasMovimiento"), QStringLiteral("Teclas de movimiento"), QStringLiteral("move"), K(),
            QStringLiteral("dispositivo"), QStringLiteral("MOVER")},
           [this] {
               showTab(TabCnc);
               cncPage_->openJogKeysDialog();
           });
    c->add({QStringLiteral("ayuda.exportarReporteUso"), QStringLiteral("Exportar reporte de uso"), QStringLiteral("export"), K(), g,
            QStringLiteral("AYUDA")},
           [this] { exportUsageReport(); });
    c->add({QStringLiteral("documento.cerrar"), QStringLiteral("Cerrar pestaña"), QStringLiteral("x"), K(Qt::CTRL | Qt::Key_W), g,
            QStringLiteral("PROYECTO")},
           [this] { closeDocument(activeDoc_); });
    c->add({QStringLiteral("documento.siguiente"), QStringLiteral("Siguiente pestaña"), QString(), K(Qt::CTRL | Qt::Key_Tab), g,
            QStringLiteral("PROYECTO")},
           [this] {
               if (docs_.size() > 1)
                   switchDocument((activeDoc_ + 1) % int(docs_.size()));
           });
    c->add({QStringLiteral("ayuda.reportarError"), QStringLiteral("Reportar error"), QStringLiteral("bug"),
            K(Qt::CTRL | Qt::SHIFT | Qt::Key_E), g, QStringLiteral("AYUDA"),
            QStringLiteral("Describir un error en el momento en que ocurre (se guarda con lo que se hizo justo antes)")},
           [this] { reportError(); });
    c->add({QStringLiteral("ayuda.actualizar"), QStringLiteral("Buscar actualizaciones"), QStringLiteral("refresh"), K(), g,
            QStringLiteral("AYUDA"), QStringLiteral("Descarga e instala la última versión publicada, sin desinstalar nada")},
           [this] { openUpdateDialog(pendingRelease_); });
    c->add({QStringLiteral("ayuda.atajos"), QStringLiteral("Atajos de teclado"), QStringLiteral("bolt"), K(Qt::CTRL | Qt::SHIFT | Qt::Key_K), g,
            QStringLiteral("AYUDA"), QStringLiteral("Ver y cambiar los atajos de todos los comandos")},
           [this] { openShortcutsDialog(); });
    // Modo de trabajo (selector a la izquierda de las pestañas) y nivel de detalle
    auto *modeGroup = new QActionGroup(this);
    for (auto [id, name, mode, tip] :
         {std::tuple{"modo.pcb", "Fresado PCB", board::WorkMode::Pcb, "Gerber y Excellon, placa, operaciones y trayectorias"},
          std::tuple{"modo.sender", "Sender G-code", board::WorkMode::Standard,
                     "G-code ya generado sobre un material base, con la misma calibración, simulación y envío"}}) {
        QAction *a = c->add({QLatin1String(id), QString::fromUtf8(name), QString(), K(), g, QStringLiteral("MODO"),
                             QString::fromUtf8(tip), true},
                            [this, mode = mode] { requestWorkMode(mode); });
        modeGroup->addAction(a);
    }
    c->action(QStringLiteral("modo.pcb"))->setChecked(true);
    QAction *expert = c->add({QStringLiteral("vista.modoExperto"), QStringLiteral("Modo experto"), QString(), K(), g,
                              QStringLiteral("VISTA"), QStringLiteral("Muestra todos los ajustes"), true});
    expert->setChecked(expert_);
    connect(expert, &QAction::triggered, this, [this](bool on) { setExpertMode(on); });
    // Secciones de Preparar: cada una abre su ventana flotante sobre el visor
    for (const auto &sec : sections_) {
        QString group = QStringLiteral("PLACA");
        if (sec.key == QLatin1String("programa"))
            group = QStringLiteral("IMPORTAR");
        else if (sec.key == QLatin1String("capas") || sec.key == QLatin1String("archivos"))
            group = QStringLiteral("CAPAS");
        else if (sec.key == QLatin1String("colocacion"))
            group = QStringLiteral("COLOCAR");
        else if (sec.key == QLatin1String("maquina"))
            group = QStringLiteral("MÁQUINA");
        const QString key = sec.key;
        c->add({QStringLiteral("seccion.") + key, sec.title, sec.icon, K(), QStringLiteral("preparar"), group},
               [this, key] {
                   showTab(TabPrepare);
                   toggleFloatingSection(key);
               });
    }
}

void MainWindow::buildMenus()
{
    registerCommands();
    auto *c = commands_;
    auto *mFile = menuBar()->addMenu(QStringLiteral("&Archivo"));
    for (const char *id : {"proyecto.nuevo", "proyecto.abrir", "proyecto.guardar", "proyecto.guardarComo"})
        mFile->addAction(c->action(QLatin1String(id)));
    mFile->addSeparator();
    for (const char *id : {"archivos.importar", "archivos.importarZip", "archivos.recargarGcode"})
        mFile->addAction(c->action(QLatin1String(id)));
    mFile->addSeparator();
    mFile->addAction(c->action(QStringLiteral("archivos.quitarCapas")));
    mFile->addSeparator();
    mFile->addAction(c->action(QStringLiteral("aplicacion.inicio")));
    mFile->addAction(c->action(QStringLiteral("aplicacion.salir")));

    auto *mEdit = menuBar()->addMenu(QStringLiteral("&Edición"));
    mEdit->addAction(actUndo_);
    mEdit->addAction(actRedo_);
    auto updateUndo = [this] {
        actUndo_->setEnabled(history_->canUndo());
        actRedo_->setEnabled(history_->canRedo());
        const QString u = history_->undoText(), r = history_->redoText();
        actUndo_->setText(u.isEmpty() ? QStringLiteral("Deshacer") : QStringLiteral("Deshacer: %1").arg(u));
        actRedo_->setText(r.isEmpty() ? QStringLiteral("Rehacer") : QStringLiteral("Rehacer: %1").arg(r));
    };
    connect(history_, &UndoHistory::changed, this, updateUndo);
    updateUndo();

    auto *mView = menuBar()->addMenu(QStringLiteral("&Ver"));
    mView->addAction(c->action(QStringLiteral("vista.ajustar")));
    mView->addAction(c->action(QStringLiteral("vista.acercar")));
    mView->addAction(c->action(QStringLiteral("vista.alejar")));
    mView->addSeparator();
    auto *actMessages = messagesDock_->toggleViewAction();
    actMessages->setText(QStringLiteral("Historial de mensajes"));
    actMessages->setObjectName(QStringLiteral("verMensajes"));
    mView->addAction(actMessages);
    actDark_ = mView->addAction(QStringLiteral("Tema oscuro"));
    actDark_->setObjectName(QStringLiteral("temaOscuro"));
    actDark_->setCheckable(true);
    actDark_->setChecked(theme::current() == theme::Mode::Dark);
    connect(actDark_, &QAction::toggled, this, &MainWindow::setThemeMode);
    // Color complementario (acento): propuestos o uno a elección
    auto *mAccent = mView->addMenu(QStringLiteral("Color de acento"));
    mAccent->setObjectName(QStringLiteral("menuAcento"));
    auto *accentGroup = new QActionGroup(mAccent);
    for (const auto &[name, color] : theme::accentPresets()) {
        QPixmap sw(14, 14);
        sw.fill(color);
        auto *a = mAccent->addAction(QIcon(sw), name);
        a->setCheckable(true);
        a->setChecked(theme::accentBase() == color);
        a->setData(color);
        accentGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, color] { setAccentColor(color); });
    }
    mAccent->addSeparator();
    mAccent->addAction(QStringLiteral("Otro color…"), this, [this] {
        const QColor c = QColorDialog::getColor(theme::accentBase(), this, QStringLiteral("Color de acento"));
        if (c.isValid())
            setAccentColor(c);
    });
    mView->addAction(c->action(QStringLiteral("vista.modoExperto")));
    mView->addSeparator();
    for (const QString &id : c->ids(QStringLiteral("global"), QStringLiteral("PESTANAS")))
        mView->addAction(c->action(id));

    auto *mTools = menuBar()->addMenu(QStringLiteral("&Herramientas"));
    mTools->addAction(c->action(QStringLiteral("herramientas.biblioteca")));

    auto *mMachine = menuBar()->addMenu(QStringLiteral("&Máquina"));
    mMachine->addAction(c->action(QStringLiteral("maquina.perfiles")));
    mMachine->addAction(c->action(QStringLiteral("maquina.teclasMovimiento")));
    mMachine->addAction(QStringLiteral("Ubicación de los perfiles"), this, [this] {
        QMessageBox::information(this, QStringLiteral("Perfiles de máquina"),
                                 QStringLiteral("Los perfiles se guardan como JSON en:\n%1").arg(store_->directory()));
    });

    auto *mHelp = menuBar()->addMenu(QStringLiteral("A&yuda"));
    // Registro de uso (monitoreo del flujo de trabajo, solo en este equipo)
    mHelp->addAction(c->action(QStringLiteral("ayuda.atajos")));
    mHelp->addAction(c->action(QStringLiteral("ayuda.actualizar")));
    mHelp->addAction(c->action(QStringLiteral("ayuda.reportarError")));
    auto *mUsage = mHelp->addMenu(QStringLiteral("Registro de uso"));
    mUsage->setObjectName(QStringLiteral("menuRegistroUso"));
    auto *actUsage = mUsage->addAction(QStringLiteral("Registrar el uso"));
    actUsage->setObjectName(QStringLiteral("registrarUso"));
    actUsage->setCheckable(true);
    actUsage->setChecked(UsageLog::savedEnabled());
    actUsage->setToolTip(QStringLiteral("Guarda en este equipo qué páginas, operaciones y opciones se usan, y los errores, "
                                        "para mejorar la interfaz según el uso real."));
    connect(actUsage, &QAction::toggled, this, [](bool on) {
        UsageLog::setSavedEnabled(on);
        auto &log = UsageLog::instance();
        if (on && !log.isActive()) {
            log.start();
            log.setPage(QString());
        } else if (!on && log.isActive()) {
            log.log(QStringLiteral("registro_desactivado"));
            log.stop();
        }
    });
    mUsage->addAction(c->action(QStringLiteral("ayuda.exportarReporteUso")));
    mUsage->addAction(QStringLiteral("Abrir carpeta de registros"), this, [] {
        const QString dir = UsageLog::instance().isActive() ? UsageLog::instance().directory() : UsageLog::defaultDirectory();
        QDir().mkpath(dir);
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
    });
    mHelp->addSeparator();
    mHelp->addAction(QStringLiteral("Acerca de Adza PCB Studio"), this, [this] {
        QMessageBox::about(
            this, QStringLiteral("Acerca de Adza PCB Studio"),
            QStringLiteral("<h3>Adza PCB Studio %1</h3>"
                           "<p>Preparación, simulación y fabricación de PCB por fresado CNC.</p>"
                           "<p>Licencia MIT. Usa Qt (LGPLv3), Clipper2 (Boost 1.0) y miniz (MIT).</p>"
                           "<p><b>Estado:</b> importación y visualización 2D/3D de Gerber/Excellon, proyectos, "
                           "placa y material, herramientas, perfiles de máquina, operaciones de fabricación con "
                           "pausas, G-code para GRBL 1.1, simulación, y calibración y envío con una máquina "
                           "simulada. La conexión con la CNC real llega en la Etapa G.</p>")
                .arg(QApplication::applicationVersion()));
    });

    // Cinta: los menús de siempre pasan al botón ≡ (la barra de menús queda oculta, sus
    // acciones y atajos siguen funcionando) y los grupos de comandos se rellenan
    QMenu *appMenu = appMenuButton_->menu();
    for (QAction *top : menuBar()->actions())
        if (QMenu *m = top->menu())
            appMenu->addMenu(m);
    menuBar()->setVisible(false);
    fillRibbon();
}

// ---------------------------------------------------------------------------
void MainWindow::chooseGcodeFiles()
{
    QSettings s;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, QStringLiteral("Abrir programa G-code"), s.value(QStringLiteral("rutas/gcode")).toString(),
        QStringLiteral("G-code (*.nc *.gcode *.ngc *.tap *.cnc *.gc *.txt);;Todos los archivos (*)"));
    if (files.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/gcode"), QFileInfo(files.first()).absolutePath());
    importGcode(files);
}

void MainWindow::importGcode(const QStringList &paths)
{
    {
        QJsonArray names;
        for (const QString &p : paths)
            names.append(QFileInfo(p).fileName());
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("abrir_gcode")}, {QStringLiteral("archivos"), names}});
    }
    QList<GcodeSource> add;
    for (const QString &p : paths) {
        QFile f(p);
        if (!f.open(QIODevice::ReadOnly)) {
            messages_->addMessage(Severity::Error, QFileInfo(p).fileName(), QStringLiteral("No se pudo leer: %1").arg(f.errorString()));
            continue;
        }
        GcodeSource g;
        g.name = QFileInfo(p).fileName();
        g.origin = QFileInfo(p).absoluteFilePath();
        g.text = f.readAll();
        add.append(g);
    }
    if (!add.isEmpty()) {
        model_->addGcodePrograms(add);
        showTab(TabPrepare);
        statusBar()->showMessage(QStringLiteral("Abiertos %1 programa(s) G-code").arg(add.size()), 6000);
    }
    emit importFinished();
}

void MainWindow::applyProgramTransforms(const QList<gcode::JobTransform> &ts)
{
    QHash<QString, gcode::JobTransform> gs;
    for (const QString &g : model_->placementGroups())
        gs.insert(g, model_->groupTransform(g));
    applyPlacement(ts, gs);
}

void MainWindow::applyPlacement(const QList<gcode::JobTransform> &ts, const QHash<QString, gcode::JobTransform> &gs)
{
    const auto &p = model_->sectionPlan();
    if (!model_->isStandardMode() || !p.enabled || p.done.empty()) {
        model_->setPlacement(ts, gs);
        return;
    }
    ProjectModel tmp;
    tmp.setWorkMode(model_->workMode());
    tmp.restore(model_->snapshot());
    tmp.setPlacement(ts, gs);
    const StandardJob oldJob = buildStandardJob(*model_, machine_), newJob = buildStandardJob(tmp, machine_);
    const SectionsView ov = app::sectionsView(*model_, oldJob, machine_, -1);
    if (!ov.doneValid) {
        model_->setPlacement(ts, gs);
        return;
    }
    const SectionsView nv = app::sectionsView(tmp, newJob, machine_, -1);
    const auto r = calib::remapDone(ov.assignment, ov.programs, p.done, nv.assignment, nv.programs);
    calib::SectionPlan np = p;
    np.done = r.done;
    np.programKey = nv.programKey;
    for (size_t k = 0; k < np.sections.size(); ++k) {
        bool pending = false;
        for (size_t i = 0; i < nv.assignment.pieces.size(); ++i)
            pending = pending || (nv.assignment.pieces[i].section == static_cast<int>(k) && !np.done[i]);
        if (pending)
            np.sections[k].cut = false;
    }
    model_->setPlacement(ts, gs, &np);
    if (r.lostDone)
        statusBar()->showMessage(QStringLiteral("Se movió lo que ya estaba cortado: %1 trozo(s) hechos vuelven a estar por hacer (los "
                                                "de los demás programas se conservan).")
                                     .arg(r.lostDone),
                                 8000);
}

void MainWindow::reloadGcodeInteractive(int index)
{
    const auto &progs = model_->gcodePrograms();
    if (index < 0)
        index = gcodePanel_->selectedFile();
    if (index < 0 && progs.size() == 1)
        index = 0;
    if (!model_->isStandardMode() || index < 0 || index >= progs.size()) {
        popup::info(this, QStringLiteral("Recargar G-code"), QStringLiteral("Elija en Preparar el programa G-code que quiere recargar."));
        return;
    }
    const GcodeSource &cur = progs[index];
    // Si el archivo de origen cambió en disco, se ofrece directamente
    if (!cur.origin.isEmpty()) {
        QFile f(cur.origin);
        if (f.open(QIODevice::ReadOnly) && f.readAll() != cur.text
            && popup::question(this, QStringLiteral("Recargar G-code"),
                               QStringLiteral("«%1» cambió en disco desde que se abrió:\n%2\n\n¿Recargarlo desde ahí?")
                                   .arg(cur.name, cur.origin),
                               true)) {
            reloadGcode(index, cur.origin);
            return;
        }
    }
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Recargar «%1»").arg(cur.name), cur.origin,
        QStringLiteral("G-code (*.nc *.gcode *.ngc *.tap *.cnc *.gc *.txt);;Todos los archivos (*)"));
    if (!path.isEmpty())
        reloadGcode(index, path);
}

bool MainWindow::reloadGcode(int index, const QString &path)
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("recargar_gcode")},
                                        {QStringLiteral("archivo"), QFileInfo(path).fileName()}});
    const auto &progs = model_->gcodePrograms();
    if (!model_->isStandardMode() || index < 0 || index >= progs.size())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        popup::warning(this, QStringLiteral("Recargar G-code"), QStringLiteral("No se pudo leer «%1»: %2").arg(path, f.errorString()));
        return false;
    }
    GcodeSource src = progs[index];
    src.text = f.readAll();
    src.name = QFileInfo(path).fileName();
    src.origin = QFileInfo(path).absoluteFilePath();
    // El cambio, ensayado en una copia del proyecto
    ProjectModel tmp;
    tmp.setWorkMode(model_->workMode());
    tmp.restore(model_->snapshot());
    tmp.replaceGcodeProgram(index, src);
    const StandardJob oldJob = buildStandardJob(*model_, machine_), newJob = buildStandardJob(tmp, machine_);
    QStringList warn;
    // Validación (como al importar) y avisos nuevos (placa, recorrido…)
    if (static_cast<size_t>(index) < newJob.fileDiagnostics.size()) {
        const auto &nd = newJob.fileDiagnostics[static_cast<size_t>(index)];
        QSet<QString> before;
        if (static_cast<size_t>(index) < oldJob.fileDiagnostics.size())
            for (const auto &d : oldJob.fileDiagnostics[static_cast<size_t>(index)])
                before.insert(QString::fromStdString(d.message));
        int errors = 0;
        for (const auto &d : nd) {
            const QString msg = QString::fromStdString(d.message);
            if (d.severity == Severity::Error) {
                if (++errors <= 3)
                    warn << QStringLiteral("Error%1: %2").arg(d.line > 0 ? QStringLiteral(" (línea %1)").arg(d.line) : QString(), msg);
            } else if (d.severity == Severity::Warning && !before.contains(msg)) {
                warn << QStringLiteral("Aviso nuevo%1: %2").arg(d.line > 0 ? QStringLiteral(" (línea %1)").arg(d.line) : QString(), msg);
            }
        }
        if (errors > 3)
            warn << QStringLiteral("… y %1 errores más.").arg(errors - 3);
    }
    // Tamaño de lo que corta
    auto boundsOf = [](const StandardJob &j, int i, double &x0, double &y0, double &x1, double &y1) {
        return static_cast<size_t>(i) < j.programs.size() && j.programs[static_cast<size_t>(i)]
               && gcode::feedBounds(*j.programs[static_cast<size_t>(i)], x0, y0, x1, y1);
    };
    {
        double a0, b0, a1, b1, c0, d0, c1, d1;
        const bool o = boundsOf(oldJob, index, a0, b0, a1, b1), n = boundsOf(newJob, index, c0, d0, c1, d1);
        if (o && n && (std::fabs((a1 - a0) - (c1 - c0)) > 0.01 || std::fabs((b1 - b0) - (d1 - d0)) > 0.01))
            warn << QStringLiteral("Cambia de tamaño: lo que corta pasa de %1 × %2 a %3 × %4 mm.")
                        .arg(a1 - a0, 0, 'f', 2)
                        .arg(b1 - b0, 0, 'f', 2)
                        .arg(c1 - c0, 0, 'f', 2)
                        .arg(d1 - d0, 0, 'f', 2);
        const auto &mat = model_->material();
        if (n && (c0 < -0.01 || d0 < -0.01 || c1 > mat.width + 0.01 || d1 > mat.height + 0.01))
            warn << QStringLiteral("Se sale de la placa (corta de X %1 a %2 e Y %3 a %4; la placa mide %5 × %6 mm).")
                        .arg(c0, 0, 'f', 1)
                        .arg(c1, 0, 'f', 1)
                        .arg(d0, 0, 'f', 1)
                        .arg(d1, 0, 'f', 1)
                        .arg(mat.width, 0, 'f', 0)
                        .arg(mat.height, 0, 'f', 0);
        if (n && !model_->sectionPlan().enabled && (c1 - c0 > machine_.travelX + 0.01 || d1 - d0 > machine_.travelY + 0.01))
            warn << QStringLiteral("Es mayor que el recorrido de la máquina (%1 × %2 mm).").arg(machine_.travelX).arg(machine_.travelY);
        // El mapa de alturas ya no cubre el trabajo
        const auto &hm = model_->calibration().side(board::MachiningSide::Top).heightMap;
        if (n && hm.measured() && !hm.covers(c0, d0, c1, d1) && (!o || hm.covers(a0, b0, a1, b1)))
            warn << QStringLiteral("El mapa de alturas medido ya no cubre lo que corta el programa.");
    }
    // Pivote «Centro de lo que corta»
    const auto &jt = model_->programTransform(index);
    const geo::Point po = static_cast<size_t>(index) < oldJob.pivots.size() ? oldJob.pivots[static_cast<size_t>(index)] : geo::Point(0.0, 0.0);
    const geo::Point pn = static_cast<size_t>(index) < newJob.pivots.size() ? newJob.pivots[static_cast<size_t>(index)] : geo::Point(0.0, 0.0);
    if (!jt.identity() && jt.pivot != gcode::JobTransform::Pivot::ProgramOrigin && std::hypot(pn.x - po.x, pn.y - po.y) > 0.01)
        warn << QStringLiteral("La colocación gira, espeja o escala alrededor del «Centro de lo que corta»: con el nuevo "
                               "archivo ese centro pasa de X %1, Y %2 a X %3, Y %4 (todo se coloca algo distinto).")
                    .arg(po.x, 0, 'f', 2)
                    .arg(po.y, 0, 'f', 2)
                    .arg(pn.x, 0, 'f', 2)
                    .arg(pn.y, 0, 'f', 2);
    // Unidades y herramientas
    {
        const QRegularExpression inch(QStringLiteral("\\bG0*20(?![0-9])"));
        if (inch.match(QString::fromLatin1(progs[index].text)).hasMatch() != inch.match(QString::fromLatin1(src.text)).hasMatch())
            warn << QStringLiteral("Cambian las unidades (G20 pulgadas / G21 mm).");
        auto tools = [](const StandardJob &j, int i) {
            QStringList t;
            if (static_cast<size_t>(i) < j.job.files.size())
                for (const auto &tl : j.job.files[static_cast<size_t>(i)].toolsByLine)
                    t << QString::number(tl.second.diameter, 'f', 3);
            t.removeDuplicates();
            t.sort();
            return t;
        };
        const QStringList to = tools(oldJob, index), tn = tools(newJob, index);
        if (to != tn)
            warn << QStringLiteral("Cambian las herramientas: Ø %1 → Ø %2 mm.").arg(to.join(QStringLiteral(", ")), tn.join(QStringLiteral(", ")));
    }
    // Secciones: lo hecho, emparejado por geometría
    QString summary;
    std::optional<calib::SectionPlan> plan;
    if (model_->sectionPlan().enabled) {
        const auto &p = model_->sectionPlan();
        const SectionsView ov = app::sectionsView(*model_, oldJob, machine_, -1);
        const SectionsView nv = app::sectionsView(tmp, newJob, machine_, -1);
        const bool hadDone = ov.doneValid && !p.done.empty();
        const auto r = calib::remapDone(ov.assignment, ov.programs, hadDone ? p.done : std::vector<char>{}, nv.assignment,
                                        nv.programs);
        summary = QStringLiteral("%1 trayectorias iguales (se conservan %2 hechas), %3 nuevas o cambiadas, %4 eliminadas.")
                      .arg(r.same)
                      .arg(r.keptDone)
                      .arg(r.changed)
                      .arg(r.removed);
        if (r.lostDone)
            summary += QStringLiteral(" %1 de las hechas cambiaron o ya no están (las cambiadas quedan por hacer).").arg(r.lostDone);
        if (!hadDone && !p.done.empty())
            summary += QStringLiteral(" (Lo marcado como hecho ya no correspondía a los programas: se sigue sin saber.)");
        if (nv.assignment.unplaceable.size() > ov.assignment.unplaceable.size())
            warn << QStringLiteral("%1 trozo(s) quedan fuera de todas las secciones (en violeta): mueva o añada secciones.")
                        .arg(nv.assignment.unplaceable.size());
        if (nv.assignment.fiducialHazard.size() > ov.assignment.fiducialHazard.size())
            warn << QStringLiteral("%1 trozo(s) pasan por un fiducial (se apartan para la última sección).")
                        .arg(nv.assignment.fiducialHazard.size());
        if (hadDone) {
            calib::SectionPlan np = p;
            np.done = r.done;
            np.programKey = nv.programKey;
            // Una sección «cortada» con algo nuevo por hacer vuelve a estar por cortar
            for (size_t k = 0; k < np.sections.size(); ++k) {
                bool pending = false;
                for (size_t i = 0; i < nv.assignment.pieces.size(); ++i)
                    pending = pending || (nv.assignment.pieces[i].section == static_cast<int>(k) && !np.done[i]);
                if (pending)
                    np.sections[k].cut = false;
            }
            plan = np;
        }
    } else {
        summary = src.text == progs[index].text ? QStringLiteral("El programa es idéntico al actual.")
                                                : QStringLiteral("El programa cambia.");
    }
    QString text = QStringLiteral("Recargar «%1» desde\n%2\n\n%3").arg(progs[index].name, src.origin, summary);
    if (!warn.isEmpty())
        text += QStringLiteral("\n\nAvisos:\n• ") + warn.join(QStringLiteral("\n• "));
    text += QStringLiteral("\n\nSe conservan la colocación, el material, las secciones, los fiduciales, las alineaciones, "
                           "los bordes (1a) y el mapa de alturas. ¿Recargar? (Edición → Deshacer lo revierte)");
    lastReloadSummary_ = text;
    if (!popup::question(this, QStringLiteral("Recargar G-code"), text, true))
        return false;
    model_->replaceGcodeProgram(index, src, plan ? &*plan : nullptr);
    statusBar()->showMessage(QStringLiteral("Recargado «%1»: %2").arg(src.name, summary), 8000);
    return true;
}

void MainWindow::refreshStandardJob()
{
    if (!model_->isStandardMode()) {
        if (standardJob_) {
            standardJob_.reset();
            viewer_->setStandardPrograms({});
            viewer3d_->setStandardPrograms({});
            simPage_->loadFiles({});
        }
        return;
    }
    auto job = std::make_shared<StandardJob>(buildStandardJob(*model_, machine_));
    standardJob_ = job;
    gcodePanel_->setJob(job);
    sectionsView_.reset();
    viewer_->setStandardMoveStates({});
    viewer_->setStandardPrograms(job->programs);
    viewer3d_->setStandardPrograms(job->programs);
    {
        std::vector<geo::Point> tabs;
        double size = 5;
        for (size_t i = 0; i < job->tabs.size(); ++i) {
            tabs.insert(tabs.end(), job->tabs[i].begin(), job->tabs[i].end());
            if (i < static_cast<size_t>(model_->gcodePrograms().size()) && !job->tabs[i].empty())
                size = model_->gcodePrograms()[static_cast<int>(i)].tabLength;
        }
        viewer_->setStandardTabs(std::move(tabs), size);
    }
    simPage_->loadFiles(job->job.files, job->programs);   // ya interpretados con los límites de la máquina
    refreshSections();
}

void MainWindow::refreshSections()
{
    if (!model_->isStandardMode() || !standardJob_ || !model_->sectionPlan().enabled) {
        if (sectionsView_ || !model_->sectionPlan().enabled) {
            sectionsView_.reset();
            viewer_->setStandardMoveStates({});
            sectionPanel_->setView(nullptr);
        }
        return;
    }
    auto v = std::make_shared<SectionsView>(
        app::sectionsView(*model_, *standardJob_, machine_, sectionPanel_->selectedSection()));
    sectionsView_ = v;
    sectionPanel_->setView(v);
    viewer_->setSelectedSection(sectionPanel_->selectedSection());
    viewer_->setStandardMoveStates(v->moveState);
}

void MainWindow::chooseFiles()
{
    if (model_->isStandardMode()) {
        chooseGcodeFiles();
        return;
    }
    QSettings s;
    const QStringList files = QFileDialog::getOpenFileNames(
        this, QStringLiteral("Importar archivos de fabricación"),
        s.value(QStringLiteral("rutas/importar")).toString(), QString::fromLatin1(kFileFilter));
    if (files.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/importar"), QFileInfo(files.first()).absolutePath());
    importPaths(files);
}

void MainWindow::chooseZip()
{
    QSettings s;
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Importar ZIP de fabricación"),
                                                   s.value(QStringLiteral("rutas/importar")).toString(),
                                                   QStringLiteral("ZIP (*.zip)"));
    if (f.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/importar"), QFileInfo(f).absolutePath());
    importPaths({f});
}

bool MainWindow::isImporting() const
{
    return watcher_.isRunning();
}

void MainWindow::importPaths(const QStringList &paths)
{
    if (paths.isEmpty())
        return;
    // Un proyecto .adza se abre en lugar de importarse
    if (paths.size() == 1 && paths.first().endsWith(QLatin1String(".adza"), Qt::CaseInsensitive)) {
        if (maybeSave())
            openProject(paths.first());
        emit importFinished();
        return;
    }
    // Modo Sender estándar: los archivos son programas G-code
    if (model_->isStandardMode()) {
        importGcode(paths);
        return;
    }
    if (watcher_.isRunning()) {
        pendingPaths_ << paths;
        return;
    }
    actImport_->setEnabled(false);
    actImportZip_->setEnabled(false);
    {
        QJsonArray names;
        for (const QString &p : paths)
            names.append(QFileInfo(p).fileName());
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("importar")}, {QStringLiteral("archivos"), names}});
        importClock_.start();
    }
    statusBar()->showMessage(QStringLiteral("Importando %1 archivo(s)…").arg(paths.size()));
    QApplication::setOverrideCursor(Qt::BusyCursor);
    cancel_ = std::make_shared<std::atomic_bool>(false);
    auto cancel = cancel_;
    watcher_.setFuture(QtConcurrent::run([paths, cancel] { return importFiles(paths, cancel.get()); }));
}

void MainWindow::onImportDone()
{
    QApplication::restoreOverrideCursor();
    actImport_->setEnabled(true);
    actImportZip_->setEnabled(true);
    const ImportResult r = watcher_.result();
    {
        qint64 errors = 0, warnings = 0;
        for (const auto &m : r.messages) {
            errors += m.severity == Severity::Error;
            warnings += m.severity == Severity::Warning;
        }
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("importar_terminado")},
                                            {QStringLiteral("capas"), static_cast<qint64>(r.layers.size())},
                                            {QStringLiteral("errores"), errors},
                                            {QStringLiteral("avisos"), warnings},
                                            {QStringLiteral("duracion_ms"), importClock_.isValid() ? importClock_.elapsed() : 0}});
    }
    messages_->addMessages(r.messages);
    if (!r.layers.isEmpty()) {
        model_->addLayers(r.layers);
        viewer_->fitToContent();
        showTab(TabPrepare);
    }
    int unknown = 0;
    for (const auto &l : r.layers)
        unknown += l.detected.function == layers::LayerFunction::Unknown;
    statusBar()->showMessage(QStringLiteral("Importadas %1 capa(s)%2")
                                 .arg(r.layers.size())
                                 .arg(unknown ? QStringLiteral(", %1 sin función asignada").arg(unknown) : QString()),
                             8000);
    if (!pendingPaths_.isEmpty()) {
        const QStringList next = pendingPaths_;
        pendingPaths_.clear();
        importPaths(next);
        return;
    }
    emit importFinished();
}

void MainWindow::refreshFileTable()
{
    fileTable_->setRowCount(model_->count());
    for (int i = 0; i < model_->count(); ++i) {
        const LayerItem &l = model_->at(i);
        auto set = [&](int c, const QString &t, const QString &tip = {}) {
            auto *it = new QTableWidgetItem(t);
            if (!tip.isEmpty())
                it->setToolTip(tip);
            fileTable_->setItem(i, c, it);
        };
        set(0, l.source.name, l.source.origin);
        set(1, l.source.format == SourceFormat::Gerber ? QStringLiteral("Gerber") : QStringLiteral("Excellon"));
        QString fn = QString::fromUtf8(layers::displayName(l.function));
        if (l.functionAssignedManually)
            fn += QStringLiteral(" (manual)");
        set(2, fn);
        set(3,
            QStringLiteral("%1 — %2").arg(QString::fromUtf8(layers::confidenceName(l.source.detected.confidence)),
                                          QString::fromStdString(l.source.detected.reason)),
            QString::fromStdString(l.source.detected.reason));
        set(4, QString::number(l.source.warningCount));
        set(5, QString::number(l.source.errorCount));
        if (l.function == layers::LayerFunction::Unknown)
            fileTable_->item(i, 2)->setForeground(QColor(200, 120, 0));
        if (l.source.errorCount)
            fileTable_->item(i, 5)->setForeground(QColor(192, 57, 43));
    }
}

// ---------------------------------------------------------------------------
void MainWindow::reloadMachines()
{
    machineCombo_->clear();
    machineCombo_->addItems(store_->names());
    const QString active = store_->activeName();
    machineCombo_->setCurrentText(active);
    setActiveMachine(active);
}

void MainWindow::setActiveMachine(const QString &name)
{
    QString err;
    machine::MachineProfile p;
    if (name.isEmpty() || !store_->load(name, p, &err)) {
        machineSummary_->setText(QStringLiteral("<span style='color:#c0392b'>No hay una máquina válida activa.</span>"));
        statusMachine_->setText(QStringLiteral("Máquina: —"));
        return;
    }
    store_->setActiveName(name);
    machine_ = p;
    for (auto *nav : {navPrep_, navOps_})
        if (nav)
            nav->setMachineName(name);
    if (auto *cal = calibrationPage())
        cal->refresh();   // sondas del perfil en Dispositivo → Calibración
    viewer_->setMachine(p);
    boardPanel_->setMachine(p);
    materialPanel_->setMachine(p);
    refreshStandardJob();
    const auto *probe = p.activeProbeConfig();
    const auto diags = machine::validate(p);
    machineSummary_->setText(
        QStringLiteral("%1<br>Área útil: <b>%2 × %3 × %4 mm</b><br>Controlador: %5 · %6 baudios<br>"
                       "Sondas: %7 (activa: %8)%9")
            .arg(QString::fromStdString(p.model).toHtmlEscaped())
            .arg(p.travelX)
            .arg(p.travelY)
            .arg(p.travelZ)
            .arg(QString::fromUtf8(machine::controllerName(p.controller)))
            .arg(p.baudRate)
            .arg(p.probes.size())
            .arg(probe ? QString::fromStdString(probe->name).toHtmlEscaped() : QStringLiteral("ninguna"))
            .arg(hasErrors(diags) ? QStringLiteral("<br><span style='color:#c0392b'>El perfil tiene errores: "
                                                   "revíselo en «Gestionar máquinas».</span>")
                                  : QString()));
    statusMachine_->setText(QStringLiteral("Máquina: %1").arg(name));
}

void MainWindow::openMachineDialog()
{
    MachineProfileDialog dlg(store_.get(), this);
    connect(&dlg, &MachineProfileDialog::profilesChanged, this, &MainWindow::reloadMachines);
    dlg.exec();
    reloadMachines();
}

void MainWindow::showTab(Tab t)
{
    const int i = std::clamp(static_cast<int>(t), 0, pages_->count() - 1);
    pages_->setCurrentIndex(i);
    tabButtons_[i]->setChecked(true);
    if (ribbon_)
        ribbon_->setCurrentTab(i);
}

MainWindow::Tab MainWindow::currentTab() const
{
    return static_cast<Tab>(pages_->currentIndex());
}

QWidget *MainWindow::page(Tab t) const
{
    return pages_->widget(static_cast<int>(t));
}

void MainWindow::setExpertMode(bool expert)
{
    if (expert != expert_)
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("modo_experto")}, {QStringLiteral("activo"), expert}});
    expert_ = expert;
    if (QAction *a = commands_ ? commands_->action(QStringLiteral("vista.modoExperto")) : nullptr)
        a->setChecked(expert);
    theme::applyExpertMode(this, expert);
    refreshSectionVisibility();
    if (opsPage_)
        opsPage_->setSimpleMode(!expert);
    QSettings().setValue(QStringLiteral("interfaz/experto"), expert);
}

void MainWindow::setWorkMode(board::WorkMode m, bool animated)
{
    animateMode_ = animated;
    if (m != model_->workMode())
        usage(QStringLiteral("operacion"),
              {{QStringLiteral("nombre"), QStringLiteral("modo_trabajo")},
               {QStringLiteral("modo"), m == board::WorkMode::Standard ? QStringLiteral("estandar") : QStringLiteral("pcb")}});
    if (m == model_->workMode())
        applyWorkMode(animated);   // p. ej. botón pulsado otra vez: deja la interfaz coherente
    else
        model_->setWorkMode(m);
    animateMode_ = true;
}

bool MainWindow::requestWorkMode(board::WorkMode m, int autoChoice, bool autoConfirm)
{
    if (m == model_->workMode() || model_->isEmptyDocument()) {
        setWorkMode(m);
        return m == model_->workMode();
    }
    const bool toStd = m == board::WorkMode::Standard;
    const QString target = toStd ? QStringLiteral("Sender G-code") : QStringLiteral("Fresado PCB");
    const QString what = toStd ? QStringLiteral("capas, placa y operaciones de PCB") : QStringLiteral("programas G-code");
    const int c = popup::choice(this, QStringLiteral("Cambiar a %1").arg(target),
                                QStringLiteral("Este archivo ya tiene trabajo (%1). Si lo cambia a «%2» se borrará lo hecho "
                                               "en él.\n\nPuede crear un archivo nuevo en «%2» y conservar este.")
                                    .arg(what, target),
                                {QStringLiteral("Crear un archivo nuevo"), QStringLiteral("Continuar y borrar"),
                                 QStringLiteral("Cancelar")},
                                autoChoice);
    if (c == 0) {
        if (addDocument() < 0) {
            applyWorkMode(false);
            return false;
        }
        setWorkMode(m);
        return true;
    }
    if (c == 1 && popup::question(this, QStringLiteral("Confirmar"),
                                  QStringLiteral("¿Seguro? Se borrará %1 de este archivo y no se puede deshacer.").arg(what),
                                  false, autoConfirm ? 1 : 0)) {
        ProjectDocument blank;
        blank.mode = m;
        blank.filePath = model_->filePath();
        model_->loadDocument(blank);
        model_->setModified(true);
        setWorkMode(m);
        usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("modo_trabajo_borrando")}});
        return true;
    }
    applyWorkMode(false);   // vuelve a marcar el modo actual en el menú
    return false;
}

void MainWindow::openUpdateDialog(const std::optional<update::Release> &known)
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("buscar_actualizaciones")}});
    UpdateDialog dlg(this);
    QString script;
    connect(&dlg, &UpdateDialog::installReady, this, [&script](const QString &s) { script = s; });
    if (known)
        dlg.showRelease(*known);
    else
        QTimer::singleShot(0, &dlg, &UpdateDialog::check);
    dlg.exec();
    if (script.isEmpty())
        return;
    // Se cierra como siempre (pide guardar lo pendiente); si se cancela, no se instala
    if (!close())
        return;
    QProcess::startDetached(QStringLiteral("cmd.exe"), {QStringLiteral("/c"), QDir::toNativeSeparators(script)});
    QTimer::singleShot(0, qApp, &QApplication::quit);
}

void MainWindow::checkUpdatesAtStart()
{
    // Al abrir (si está activado): solo avisa; nada se descarga sin pedirlo
    if (!QSettings().value(QStringLiteral("actualizaciones/alIniciar"), true).toBool()
        || QGuiApplication::platformName() == QLatin1String("offscreen") || qEnvironmentVariableIsSet("ADZA_SIN_ACTUALIZAR")
        || !update::Client::available())
        return;
    auto *client = new update::Client(this);
    connect(client, &update::Client::failed, client, &QObject::deleteLater);
    connect(client, &update::Client::checked, this, [this, client](const update::Release &r) {
        client->deleteLater();
        if (update::compareVersions(r.version, QApplication::applicationVersion()) <= 0)
            return;
        pendingRelease_ = r;
        messages_->addMessage(Severity::Info, QString(),
                              QStringLiteral("Hay una versión nueva de Adza PCB Studio (%1): Configuración → Buscar "
                                             "actualizaciones")
                                  .arg(r.version));
    });
    client->checkLatest(update::repository());
}

board::WorkMode MainWindow::workMode() const
{
    return model_->workMode();
}

void MainWindow::applyWorkMode(bool animated)
{
    const bool standard = model_->isStandardMode();
    if (commands_ && commands_->action(QStringLiteral("modo.pcb"))) {
        commands_->action(standard ? QStringLiteral("modo.sender") : QStringLiteral("modo.pcb"))->setChecked(true);
        // El modo estándar trabaja con G-code ya generado: sin crear operaciones ni generar
        for (const QString &id : commands_->ids(QStringLiteral("operaciones")))
            commands_->action(id)->setEnabled(!standard);
    }
    if (modeSelector_)
        modeSelector_->setText((standard ? QStringLiteral("SENDER G-CODE") : QStringLiteral("FRESADO PCB")) + QStringLiteral("  \u25BE"));
    veil_->setShown(standard, animated);
    // El modo estándar trabaja con G-code ya generado: sin operaciones ni «Generar»
    animateVisible(tabButtons_[TabOperations], !standard, animated);
    if (standard && currentTab() == TabOperations)
        showTab(TabPrepare);
    if (standard && viewStack_->currentWidget() == viewer3d_)
        setView(View::Top);   // la vista 3D muestra la placa
    refreshSectionVisibility();
    if (animated)
        fadeIn(sideStack_, 300);
    viewer_->update();
}

void MainWindow::refreshSectionVisibility()
{
    if (!model_ || sections_.isEmpty())
        return;
    const int bit = model_->isStandardMode() ? kStandardMode : kPcbMode;
    for (int i = 0; i < sections_.size(); ++i) {
        auto &sec = sections_[i];
        const bool show = (sec.modes & bit) && (expert_ || !theme::isExpertOnly(sec.widget));
        if (!show && floating_ == i)
            returnFloatingSection();
        if (floating_ != i)
            sec.widget->setVisible(show);
        if (sec.railButton)
            sec.railButton->setVisible(show);
        if (QAction *a = commands_ ? commands_->action(QStringLiteral("seccion.") + sec.key) : nullptr)
            a->setVisible(show);
    }
    const bool standard = bit == kStandardMode;
    if (railImport_)
        railImport_->setToolTip(standard ? QStringLiteral("Abrir programa G-code") : QStringLiteral("Importar archivos de fabricación"));
    if (actMenuGcode_) {
        actMenuFab_->setVisible(!standard);
        actMenuZip_->setVisible(!standard);
        actMenuGcode_->setVisible(standard);
    }
    if (actImport_) {
        actImport_->setText(standard ? QStringLiteral("Abrir programa G-code…") : QStringLiteral("Importar archivos de fabricación…"));
        actImportZip_->setVisible(!standard);
    }
}

void MainWindow::setThemeMode(bool dark)
{
    const auto m = dark ? theme::Mode::Dark : theme::Mode::Light;
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("tema")},
                                        {QStringLiteral("modo"), dark ? QStringLiteral("oscuro") : QStringLiteral("claro")}});
    theme::apply(*qApp, m);
    theme::save(m);
    if (actDark_)
        actDark_->setChecked(dark);
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
}

void MainWindow::setAccentColor(const QColor &c)
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("color_acento")}, {QStringLiteral("color"), c.name()}});
    theme::setAccent(c);
    theme::saveAccent(c);
    theme::apply(*qApp, theme::current());
    if (auto *menu = findChild<QMenu *>(QStringLiteral("menuAcento")))
        for (QAction *a : menu->actions())
            if (a->isCheckable())
                a->setChecked(a->data().value<QColor>() == theme::accentBase());
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
}

void MainWindow::openSendDialog()
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("enviar_cnc")}});
    showTab(TabCnc);
    cncPage_->openSendDialog();
}

QPixmap MainWindow::grabToolDialog()
{
    ToolLibraryDialog dlg(toolStore_.get(), &machine_, this);
    dlg.show();
    QApplication::processEvents();
    return dlg.grab();
}

QPixmap MainWindow::grabMachineDialog()
{
    MachineProfileDialog dlg(store_.get(), this);
    dlg.show();
    QApplication::processEvents();
    return dlg.grab();
}

// ---------------------------------------------------------------------------
void MainWindow::closeEvent(QCloseEvent *e)
{
    // Con un programa enviándose a la CNC no se cierra sin detenerlo antes
    if (cncPage_->sender()->busy()) {
        if (!popup::question(this, QStringLiteral("Salir"),
                             QStringLiteral("Se está enviando un programa a la CNC. Si sale, la máquina se detendrá "
                                            "(retención y reinicio). ¿Detener y salir?"),
                             false)) {
            e->ignore();
            return;
        }
        cncPage_->stopJob();
    }
    // Cada pestaña con cambios: se pasa a ella y se pregunta
    for (int i = 0; i < docs_.size(); ++i) {
        const bool mod = i == activeDoc_ ? model_->isModified() : docs_[i].modified;
        if (!mod)
            continue;
        if (!switchDocument(i) || !maybeSave()) {
            e->ignore();
            return;
        }
        model_->setModified(false);
    }
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("salir")}});
    QSettings s;
    s.setValue(QStringLiteral("ventana/geometria"), saveGeometry());
    s.setValue(QStringLiteral("ventana/estado"), saveState(kWindowStateVersion));
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    QStringList paths;
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile())
            paths << u.toLocalFile();
    importPaths(paths);
}

// ---------------------------------------------------------------------------
// Operaciones / herramientas
// ---------------------------------------------------------------------------
QWidget *MainWindow::buildOperationsPage()
{
    opsPage_ = new OperationsPage(model_, toolStore_.get(), [this] { return machine_; });
    connect(opsPage_, &OperationsPage::simulateRequested, this, [this](const std::vector<cam::GcodeFile> &files) {
        simPage_->loadFiles(files);
        showTab(TabSimulation);
    });
    return opsPage_;
}

void MainWindow::refreshToolSummary()
{
    QString err;
    toolStore_->load(&err);
    if (!err.isEmpty())
        messages_->addMessage(Severity::Warning, QStringLiteral("Herramientas"), err);
    if (opsPage_)
        opsPage_->refreshTools();
}

void MainWindow::openToolLibrary()
{
    ToolLibraryDialog dlg(toolStore_.get(), &machine_, this);
    dlg.exec();
    refreshToolSummary();
}

// ---------------------------------------------------------------------------
// Vistas
// ---------------------------------------------------------------------------
void MainWindow::setView(View v)
{
    if (v == View::ThreeD) {
        viewStack_->setCurrentWidget(viewer3d_);
        actView3D_->setChecked(true);
    } else {
        viewer_->setViewSide(v == View::Top ? PcbViewer::ViewSide::Top : PcbViewer::ViewSide::Bottom);
        viewStack_->setCurrentWidget(viewer_);
        (v == View::Top ? actViewTop_ : actViewBottom_)->setChecked(true);
    }
    if (viewBar_)
        viewBar_->setView(v == View::ThreeD ? ViewBar::ThreeD : v == View::Bottom ? ViewBar::Bottom : ViewBar::Top);
    for (auto *a : actions2D_)
        a->setEnabled(v != View::ThreeD);
}

// ---------------------------------------------------------------------------
// Proyecto
// ---------------------------------------------------------------------------
void MainWindow::updateTitle()
{
    const QString name = model_->filePath().isEmpty() ? QStringLiteral("Sin título")
                                                       : QFileInfo(model_->filePath()).fileName();
    setWindowTitle(QStringLiteral("%1%2 — Adza PCB Studio").arg(name, model_->isModified() ? "*" : ""));
    if (projectLabel_)
        projectLabel_->setText(name + (model_->isModified() ? QStringLiteral(" (sin guardar)") : QString()));
    refreshDocumentTabs();
    for (auto *nav : {navPrep_, navOps_})
        if (nav)
            nav->setDocumentName(name);
}

// ----- Pestañas de proyectos ------------------------------------------------
namespace {
QString documentName(const QString &path)
{
    if (path.isEmpty())
        return QStringLiteral("Sin título");
    QString n = QFileInfo(path).fileName();
    for (const char *ext : {".adza.zip", ".adza"})
        if (n.endsWith(QLatin1String(ext), Qt::CaseInsensitive))
            n.chop(int(qstrlen(ext)));
    return n;
}
} // namespace

int MainWindow::documentCount() const
{
    return int(docs_.size());
}

void MainWindow::refreshDocumentTabs()
{
    if (!docTabs_)
        return;
    const QSignalBlocker block(docTabs_);
    while (docTabs_->count() < docs_.size())
        docTabs_->addTab(QString());
    while (docTabs_->count() > docs_.size())
        docTabs_->removeTab(docTabs_->count() - 1);
    for (int i = 0; i < docs_.size(); ++i) {
        const bool active = i == activeDoc_;
        const QString path = active ? model_->filePath() : docs_[i].filePath;
        const bool mod = active ? model_->isModified() && !model_->isEmptyDocument() : docs_[i].modified;
        docTabs_->setTabText(i, documentName(path) + (mod ? QStringLiteral(" *") : QString()));
        docTabs_->setTabIcon(i, icons::icon(QStringLiteral("file")));
        if (!docTabs_->tabButton(i, QTabBar::RightSide) || !docTabs_->tabButton(i, QTabBar::RightSide)->property("cerrarDocumento").toBool()) {
            auto *x = new QToolButton;
            x->setProperty("cerrarDocumento", true);
            x->setIcon(icons::icon(QStringLiteral("x")));
            x->setIconSize(QSize(10, 10));
            x->setAutoRaise(true);
            x->setToolTip(QStringLiteral("Cerrar (Ctrl+W)"));
            connect(x, &QToolButton::clicked, this, [this, x] {
                for (int k = 0; k < docTabs_->count(); ++k)
                    if (docTabs_->tabButton(k, QTabBar::RightSide) == x) {
                        closeDocument(k);
                        return;
                    }
            });
            docTabs_->setTabButton(i, QTabBar::RightSide, x);
        }
        docTabs_->setTabToolTip(i, path.isEmpty() ? QStringLiteral("Proyecto sin guardar") : QDir::toNativeSeparators(path));
    }
    docTabs_->setCurrentIndex(activeDoc_);
}

bool MainWindow::documentSwitchBlocked()
{
    QString why;
    if (cncPage_->sender()->busy())
        why = QStringLiteral("Se está enviando un programa a la CNC.");
    else if (opsPage_->isBusy())
        why = QStringLiteral("Se están generando trayectorias.");
    else if (watcher_.isRunning())
        why = QStringLiteral("Se están importando archivos.");
    if (why.isEmpty())
        return false;
    notifications_->notify(Severity::Warning, QStringLiteral("Cambiar de proyecto"), why + QStringLiteral(" Espere a que termine."));
    return true;
}

bool MainWindow::switchDocument(int index)
{
    if (index < 0 || index >= docs_.size())
        return false;
    if (index == activeDoc_)
        return true;
    if (documentSwitchBlocked())
        return false;
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("cambiar_pestana")}});
    docs_[activeDoc_] = model_->takeDocument();
    activeDoc_ = index;
    model_->loadDocument(docs_[index]);
    docs_[index] = ProjectDocument();   // vive en el modelo mientras esté activa
    messages_->clear();
    viewer_->fitToContent();
    viewer3d_->fitToBoard();
    updateTitle();
    return true;
}

int MainWindow::addDocument()
{
    if (documentSwitchBlocked())
        return -1;
    ProjectDocument blank;
    blank.mode = model_->workMode();
    docs_.append(blank);
    const int i = int(docs_.size()) - 1;
    refreshDocumentTabs();
    if (!switchDocument(i)) {
        docs_.removeLast();
        refreshDocumentTabs();
        return -1;
    }
    showTab(TabPrepare);
    return i;
}

bool MainWindow::closeDocument(int index)
{
    if (index < 0 || index >= docs_.size())
        return false;
    if (index != activeDoc_ && !switchDocument(index))
        return false;
    if (!maybeSave())
        return false;
    if (docs_.size() == 1) {
        // La última: se queda como proyecto vacío
        model_->reset({}, board::BoardSetup{}, {}, {}, {}, calib::ProjectCalibration(), model_->workMode());
        model_->setFilePath({});
        messages_->clear();
        updateTitle();
        return true;
    }
    if (documentSwitchBlocked())
        return false;
    // Se carga la vecina y se quita esta
    const int next = index > 0 ? index - 1 : 1;
    activeDoc_ = next;
    model_->loadDocument(docs_[next]);
    docs_[next] = ProjectDocument();
    docs_.removeAt(index);
    if (activeDoc_ > index)
        --activeDoc_;
    messages_->clear();
    viewer_->fitToContent();
    viewer3d_->fitToBoard();
    updateTitle();
    return true;
}

bool MainWindow::maybeSave()
{
    if (!model_->isModified() || model_->count() == 0)
        return true;
    const auto r = QMessageBox::question(this, QStringLiteral("Proyecto modificado"),
                                         QStringLiteral("¿Guardar los cambios del proyecto?"),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    if (r == QMessageBox::Cancel)
        return false;
    if (r == QMessageBox::Save)
        return save();
    return true;
}

void MainWindow::showInnerTabs(QWidget *root, const QStringList &titles)
{
    // Abre, por orden, la pestaña interna con cada título (p. ej. Calibración → Fiduciales)
    for (const QString &t : titles)
        for (auto *tw : root->findChildren<QTabWidget *>())
            for (int i = 0; i < tw->count(); ++i)
                if (tw->tabText(i).remove(QLatin1Char('&')) == t)
                    tw->setCurrentIndex(i);
}

void MainWindow::openShortcutsDialog()
{
    ShortcutsDialog dlg(commands_, this);
    if (popup::automaticAnswers())
        return;   // pruebas: sin bucle modal
    dlg.exec();
}

void MainWindow::showHome()
{
    if (!rootStack_ || rootStack_->currentWidget() == home_)
        return;
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("inicio")}});
    UsageLog::instance().setPage(QStringLiteral("Inicio"));
    home_->refresh();
    rootStack_->setCurrentWidget(home_);
    if (auto *body = ribbon_ ? ribbon_->findChild<QWidget *>(QStringLiteral("cuerpoCinta")) : nullptr)
        body->hide();
    statusBar()->hide();
}

void MainWindow::showWork()
{
    if (!rootStack_ || rootStack_->currentWidget() != home_)
        return;
    rootStack_->setCurrentIndex(1);
    if (auto *body = ribbon_ ? ribbon_->findChild<QWidget *>(QStringLiteral("cuerpoCinta")) : nullptr)
        body->show();
    statusBar()->show();
    if (pages_->currentIndex() >= 0 && pages_->currentIndex() < tabButtons_.size())
        UsageLog::instance().setPage(tabButtons_[pages_->currentIndex()]->text());
}

bool MainWindow::isHomeVisible() const
{
    return rootStack_ && rootStack_->currentWidget() == home_;
}

void MainWindow::createFromHome(const QString &kind)
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("crear_desde_inicio")}, {QStringLiteral("tipo"), kind}});
    newProject();   // en otra pestaña si ya hay algo abierto
    if (!model_->isEmptyDocument() || !model_->filePath().isEmpty())
        return;   // no se pudo abrir otra pestaña (envío a la CNC, generación en curso)
    if (kind == QLatin1String("gcode")) {
        setWorkMode(board::WorkMode::Standard, false);
    } else if (model_->isStandardMode()) {
        setWorkMode(board::WorkMode::Pcb, false);
    }
    showWork();
    if (kind == QLatin1String("gerber"))
        chooseFiles();
    else if (kind == QLatin1String("zip"))
        chooseZip();
    else if (kind == QLatin1String("gcode"))
        chooseGcodeFiles();
}

void MainWindow::newProject()
{
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("nuevo_proyecto")}});
    // Con algo abierto, el proyecto nuevo va en otra pestaña
    if (!model_->isEmptyDocument() || !model_->filePath().isEmpty()) {
        addDocument();
        return;
    }
    // El proyecto nuevo sigue en el modo de trabajo en que se estaba
    model_->reset({}, board::BoardSetup{}, {}, {}, {}, calib::ProjectCalibration(), model_->workMode());
    model_->setFilePath({});
    messages_->clear();
    updateTitle();
    showTab(TabPrepare);
}

void MainWindow::chooseOpenProject()
{
    QSettings s;
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir proyecto"),
                                                   s.value(QStringLiteral("rutas/proyectos")).toString(),
                                                   QStringLiteral("Proyecto Adza (*.adza *.adza.zip);;Todos los archivos (*)"));
    if (f.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/proyectos"), QFileInfo(f).absolutePath());
    openProject(f);
}

bool MainWindow::openProject(const QString &path)
{
    // Ya abierto en una pestaña: se pasa a ella
    const QString canon = QFileInfo(path).absoluteFilePath();
    for (int i = 0; i < docs_.size(); ++i) {
        const QString p = i == activeDoc_ ? model_->filePath() : docs_[i].filePath;
        if (!p.isEmpty() && QFileInfo(p).absoluteFilePath() == canon) {
            const bool ok = switchDocument(i);
            showWork();
            return ok;
        }
    }
    // Con algo abierto, en una pestaña nueva
    int added = -1;
    if (!model_->isEmptyDocument() || !model_->filePath().isEmpty() || model_->isModified()) {
        added = addDocument();
        if (added < 0)
            return false;
    }
    QApplication::setOverrideCursor(Qt::BusyCursor);
    QElapsedTimer loadClock;
    loadClock.start();
    const ProjectLoadResult r = loadProject(path);
    QApplication::restoreOverrideCursor();
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("abrir_proyecto")},
                                        {QStringLiteral("archivo"), QFileInfo(path).fileName()},
                                        {QStringLiteral("ok"), r.ok},
                                        {QStringLiteral("capas"), static_cast<qint64>(r.layers.size())},
                                        {QStringLiteral("duracion_ms"), loadClock.elapsed()}});
    if (!r.ok) {
        if (added >= 0)
            closeDocument(added);
        QMessageBox::warning(this, QStringLiteral("Abrir proyecto"), r.error);
        return false;
    }
    messages_->clear();
    messages_->addMessages(r.messages);
    model_->reset(r.layers, r.board, r.placement, r.operations, r.sequence, r.calibration, r.mode, r.material, r.gcode,
                  r.jobTransform);
    model_->setFilePath(path);
    model_->setModified(false);
    if (!r.machineName.isEmpty() && r.machineName != QString::fromStdString(machine_.name))
        messages_->addMessage(Severity::Info, QFileInfo(path).fileName(),
                              QStringLiteral("El proyecto se guardó con la máquina «%1»; la activa es «%2».")
                                  .arg(r.machineName, QString::fromStdString(machine_.name)));
    viewer_->fitToContent();
    viewer3d_->fitToBoard();
    updateTitle();
    showTab(TabPrepare);
    recent::add(path);
    showWork();
    return true;
}

bool MainWindow::saveProjectAs(const QString &path)
{
    QString err;
    const bool saved = saveProject(path, *model_, QString::fromStdString(machine_.name), &err);
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("guardar_proyecto")},
                                        {QStringLiteral("archivo"), QFileInfo(path).fileName()},
                                        {QStringLiteral("ok"), saved}});
    if (!saved) {
        QMessageBox::warning(this, QStringLiteral("Guardar proyecto"), err);
        return false;
    }
    model_->setFilePath(path);
    model_->setModified(false);
    updateTitle();
    recent::add(path);
    if (viewer_->isVisible() && model_->count() > 0)
        recent::saveThumbnail(path, viewer_->grab().toImage());   // miniatura para la página de inicio
    statusBar()->showMessage(QStringLiteral("Proyecto guardado en %1").arg(path), 6000);
    return true;
}

bool MainWindow::save()
{
    if (model_->filePath().isEmpty())
        return saveAs();
    return saveProjectAs(model_->filePath());
}

bool MainWindow::saveAs()
{
    QSettings s;
    QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Guardar proyecto"),
                                             s.value(QStringLiteral("rutas/proyectos")).toString(),
                                             QStringLiteral("Proyecto Adza (*.adza)"));
    if (f.isEmpty())
        return false;
    if (!f.endsWith(QLatin1String(".adza"), Qt::CaseInsensitive))
        f += QStringLiteral(".adza");
    s.setValue(QStringLiteral("rutas/proyectos"), QFileInfo(f).absolutePath());
    return saveProjectAs(f);
}


QJsonObject MainWindow::reportError(const QString &description)
{
    // La hora, el último evento y la captura son los del momento de pulsar, no los de guardar
    const QDateTime when = QDateTime::currentDateTime();
    auto &log = UsageLog::instance();
    const qint64 seq = log.sequence();
    const QString page = log.page();
    const QImage shot = grab().toImage();
    QString text = description;
    bool attach = true;
    if (text.isEmpty()) {
        ErrorReportDialog dlg(when, shot, this);
        if (dlg.exec() != QDialog::Accepted)
            return {};
        text = dlg.description();
        attach = dlg.attachScreenshot();
    }
    const QJsonObject r = log.addErrorReport(text, when, seq, page, attach ? shot : QImage());
    notifications_->notify(Severity::Info, QStringLiteral("Reporte guardado"),
                           QStringLiteral("Error de las %1").arg(when.toString(QStringLiteral("HH:mm:ss"))));
    return r;
}

void MainWindow::exportUsageReport()
{
    const QString dir = UsageLog::instance().isActive() ? UsageLog::instance().directory() : UsageLog::defaultDirectory();
    QSettings s;
    QString base = s.value(QStringLiteral("rutas/reporteUso")).toString();
    if (base.isEmpty())
        base = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString suggested = QDir(base).filePath(
        QStringLiteral("reporte_uso_adza_%1.zip").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmm"))));
    QString f = QFileDialog::getSaveFileName(this, QStringLiteral("Exportar reporte de uso"), suggested,
                                             QStringLiteral("Reporte (*.zip)"));
    if (f.isEmpty())
        return;
    if (!f.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive))
        f += QStringLiteral(".zip");
    s.setValue(QStringLiteral("rutas/reporteUso"), QFileInfo(f).absolutePath());
    usage(QStringLiteral("operacion"), {{QStringLiteral("nombre"), QStringLiteral("exportar_reporte_uso")}});
    QString err;
    if (!UsageLog::exportReport(dir, f, &err)) {
        messages_->addMessage(Severity::Error, QStringLiteral("Reporte de uso"), err);
        return;
    }
    notifications_->notify(Severity::Info, QStringLiteral("Reporte de uso exportado"), QFileInfo(f).fileName());
}

void MainWindow::fillHeightMapRecovery(QMenu *menu)
{
    menu->clear();
    auto *title = menu->addAction(QStringLiteral("Recuperación de mapas de alturas"));
    title->setEnabled(false);
    menu->addSeparator();
    const auto records = HeightMapHistory::list();
    if (records.isEmpty()) {
        menu->addAction(QStringLiteral("No hay mapas guardados"))->setEnabled(false);
        return;
    }
    int n = 0;
    for (const auto &r : records) {
        if (++n > 15)
            break;
        auto *a = menu->addAction(r.label());
        a->setToolTip(QStringLiteral("Sonda: %1").arg(r.probe));
        const QString id = r.id;
        connect(a, &QAction::triggered, this, [this, id] { recoverHeightMap(id); });
    }
}

bool MainWindow::recoverHeightMap(const QString &id)
{
    HeightMapRecord r;
    if (!HeightMapHistory::load(id, r)) {
        popup::warning(this, QStringLiteral("Recuperar mapa de alturas"), QStringLiteral("No se pudo leer el mapa guardado."));
        return false;
    }
    const QString cara = r.side == board::MachiningSide::Top ? QStringLiteral("superior") : QStringLiteral("inferior");
    const bool replaces = model_->calibration().side(r.side).heightMap.measured();
    if (!popup::question(this, QStringLiteral("Recuperar mapa de alturas"),
                         QStringLiteral("¿Usar el mapa de alturas del %1 (%2 × %3 puntos) para la cara %4?%5\n\nSolo "
                                        "vale si la placa no se ha movido desde que se midió y el cero Z se fija en su "
                                        "punto de referencia (X %6, Y %7).")
                             .arg(r.when.toString(QStringLiteral("dd/MM/yyyy HH:mm")))
                             .arg(r.grid.nx)
                             .arg(r.grid.ny)
                             .arg(cara)
                             .arg(replaces ? QStringLiteral(" El mapa actual de esa cara se sustituye (queda en el historial).")
                                           : QString())
                             .arg(r.grid.refX, 0, 'f', 2)
                             .arg(r.grid.refY, 0, 'f', 2),
                         false, true))
        return false;
    calibrationPage()->recoverHeightMap(r.grid, r.side, r.when.toString(QStringLiteral("yyyy-MM-dd HH:mm")), r.probe);
    statusBar()->showMessage(QStringLiteral("Mapa de alturas recuperado (cara %1).").arg(cara), 8000);
    return true;
}

} // namespace adza::app
