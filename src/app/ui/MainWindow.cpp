// SPDX-License-Identifier: MIT
#include "MainWindow.h"

#include "BoardSetupPanel.h"
#include "CalibrationPage.h"
#include "CncPage.h"
#include "DesignTransformPanel.h"
#include "OperationsPage.h"
#include "CenterFrameTool.h"
#include "LayerPanel.h"
#include "MachineProfileDialog.h"
#include "MessagesPanel.h"
#include "PcbViewer.h"
#include "PcbViewer3D.h"
#include "SimulationPage.h"
#include "Theme.h"
#include "services/GcodeExport.h"
#include "ToolLibraryDialog.h"
#include "services/ProjectFile.h"
#include "services/ToolLibraryStore.h"
#include "services/MachineProfileStore.h"
#include "services/ProjectModel.h"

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
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPushButton>
#include <QScrollArea>
#include <QStyle>
#include <QSettings>
#include <QSplitter>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QStatusBar>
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
    setWindowTitle(QStringLiteral("Adza PCB Studio"));
    setAcceptDrops(true);
    resize(1400, 880);

    viewer_ = new PcbViewer(model_);
    viewer3d_ = new PcbViewer3D(model_);
    layerPanel_ = new LayerPanel(model_);
    boardPanel_ = new BoardSetupPanel(model_);
    transformPanel_ = new DesignTransformPanel(model_);

    pages_ = new QStackedWidget;
    pages_->addWidget(buildPreparePage());
    pages_->addWidget(buildOperationsPage());
    simPage_ = new SimulationPage([this] { return machine_; },
                                  [this] {
                                      SimulationPage::Stock s;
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
    pages_->addWidget(cncPage_);

    auto *central = new QWidget;
    auto *cl = new QVBoxLayout(central);
    cl->setContentsMargins(0, 0, 0, 0);
    cl->setSpacing(0);
    cl->addWidget(buildTopBar());
    cl->addWidget(pages_, 1);
    setCentralWidget(central);
    connect(simPage_, &SimulationPage::reloadRequested, opsPage_, &OperationsPage::simulate);
    connect(cncPage_, &CncPage::exportRequested, opsPage_, &OperationsPage::exportGcode);

    // Panel de mensajes
    messages_ = new MessagesPanel;
    auto *dock = new QDockWidget(QStringLiteral("Mensajes"), this);
    dock->setObjectName(QStringLiteral("dockMensajes"));
    dock->setWidget(messages_);
    dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetClosable);
    addDockWidget(Qt::BottomDockWidgetArea, dock);
    resizeDocks({dock}, {170}, Qt::Vertical);

    // Barra de estado
    statusCoords_ = new QLabel(QStringLiteral("X —  Y —"));
    statusCoords_->setMinimumWidth(210);
    statusMeasure_ = new QLabel;
    statusMachine_ = new QLabel;
    statusCnc_ = new QLabel(QStringLiteral("CNC: sin conexión"));
    statusCnc_->setToolTip(QStringLiteral("La comunicación con la máquina se implementará en la Etapa G."));
    statusBar()->addWidget(statusCoords_);
    statusBar()->addWidget(statusMeasure_, 1);
    statusBar()->addPermanentWidget(statusMachine_);
    statusBar()->addPermanentWidget(statusCnc_);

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
    if (store_->ensureDefault())
        messages_->addMessage(Severity::Info, QString(),
                              QStringLiteral("Se creó el perfil de máquina «Genmitsu 3020-PRO MAX V2» en %1")
                                  .arg(store_->directory()));
    reloadMachines();
    refreshToolSummary();
    updateTitle();
    setExpertMode(QSettings().value(QStringLiteral("interfaz/experto"), true).toBool());

    QSettings s;
    restoreGeometry(s.value(QStringLiteral("ventana/geometria")).toByteArray());
    restoreState(s.value(QStringLiteral("ventana/estado")).toByteArray());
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
    auto *bar = new QWidget;
    bar->setObjectName(QStringLiteral("barraSuperior"));
    bar->setAttribute(Qt::WA_StyledBackground, true);
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(10, 0, 12, 0);
    h->setSpacing(4);
    auto *name = new QLabel(QStringLiteral("Adza PCB Studio"));
    name->setObjectName(QStringLiteral("nombreAplicacion"));
    h->addWidget(name);
    const QStringList titles = {QStringLiteral("Preparar"), QStringLiteral("Operaciones"), QStringLiteral("Simular"),
                                QStringLiteral("Dispositivo")};
    const QStringList tips = {
        QStringLiteral("Capas del diseño, máquina, placa y material, y la colocación del diseño."),
        QStringLiteral("Secuencia de fabricación, parámetros y trayectorias."),
        QStringLiteral("Reproduce el G-code con los tiempos del planificador."),
        QStringLiteral("Control de la CNC: envío, calibración, correcciones y consola.")};
    // Grupos exclusivos separados: las pestañas y los modos están en la misma barra
    auto *tabGroup = new QButtonGroup(bar);
    auto *modeGroup = new QButtonGroup(bar);
    for (int i = 0; i < titles.size(); ++i) {
        auto *b = new QPushButton(titles[i]);
        b->setObjectName(QStringLiteral("pestana%1").arg(i));
        b->setProperty("pestana", true);
        b->setCheckable(true);
        tabGroup->addButton(b, i);
        b->setToolTip(tips[i]);
        b->setCursor(Qt::PointingHandCursor);
        connect(b, &QPushButton::clicked, this, [this, i] { showTab(static_cast<Tab>(i)); });
        tabButtons_ << b;
        h->addWidget(b);
    }
    tabButtons_.first()->setChecked(true);
    h->addStretch(1);
    projectLabel_ = new QLabel;
    projectLabel_->setObjectName(QStringLiteral("nombreProyecto"));
    h->addWidget(projectLabel_);

    btnSimple_ = new QPushButton(QStringLiteral("Simple"));
    btnExpert_ = new QPushButton(QStringLiteral("Experto"));
    btnSimple_->setObjectName(QStringLiteral("modoSimple"));
    btnExpert_->setObjectName(QStringLiteral("modoExperto"));
    btnSimple_->setToolTip(QStringLiteral("Solo lo esencial: asistente de secuencia y ajustes básicos."));
    btnExpert_->setToolTip(QStringLiteral("Todos los ajustes."));
    for (auto *b : {btnSimple_, btnExpert_}) {
        b->setCheckable(true);
        modeGroup->addButton(b);
        theme::setRole(b, theme::Role::TopBar);
        h->addWidget(b);
    }
    h->addSpacing(10);
    connect(btnSimple_, &QPushButton::clicked, this, [this] { setExpertMode(false); });
    connect(btnExpert_, &QPushButton::clicked, this, [this] { setExpertMode(true); });

    auto *gen = new QPushButton(QStringLiteral("Generar trayectorias"));
    gen->setObjectName(QStringLiteral("generarBarra"));
    gen->setToolTip(QStringLiteral("Genera todas las operaciones activas de la secuencia."));
    theme::setRole(gen, theme::Role::Primary);
    auto *send = new QPushButton(QStringLiteral("Enviar a la CNC…"));
    send->setObjectName(QStringLiteral("enviarBarra"));
    send->setToolTip(QStringLiteral("Prepara el trabajo con las correcciones y abre el diálogo de envío."));
    theme::setRole(send, theme::Role::TopBar);
    h->addWidget(gen);
    h->addWidget(send);
    connect(gen, &QPushButton::clicked, this, [this] {
        showTab(TabOperations);
        if (model_->operationCount() == 0) {
            statusBar()->showMessage(QStringLiteral("La secuencia está vacía: añada operaciones o use el asistente rápido."), 8000);
            return;
        }
        opsPage_->generateAll();
    });
    connect(send, &QPushButton::clicked, this, &MainWindow::openSendDialog);
    return bar;
}

QWidget *MainWindow::buildPreparePage()
{
    auto *split = new QSplitter;

    // --- Barra lateral: tarjetas de ajustes ------------------------------------
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *side = new QWidget;
    side->setObjectName(QStringLiteral("barraLateral"));
    auto *sv = new QVBoxLayout(side);
    sv->setContentsMargins(10, 0, 10, 10);
    sv->setSpacing(2);

    auto *gMachine = new QGroupBox(QStringLiteral("Máquina"));
    auto *ml = new QVBoxLayout(gMachine);
    machineCombo_ = new QComboBox;
    machineCombo_->setObjectName(QStringLiteral("maquinaActiva"));
    machineSummary_ = new QLabel;
    machineSummary_->setWordWrap(true);
    machineSummary_->setTextFormat(Qt::RichText);
    auto *bMachines = new QPushButton(QStringLiteral("Gestionar máquinas…"));
    ml->addWidget(machineCombo_);
    ml->addWidget(machineSummary_);
    ml->addWidget(bMachines);
    sv->addWidget(gMachine);
    connect(bMachines, &QPushButton::clicked, this, &MainWindow::openMachineDialog);
    connect(machineCombo_, &QComboBox::activated, this,
            [this](int i) { setActiveMachine(machineCombo_->itemText(i)); });

    sv->addWidget(boardPanel_);

    auto *gLayers = new QGroupBox(QStringLiteral("Capas del proyecto"));
    auto *ll = new QVBoxLayout(gLayers);
    ll->addWidget(layerPanel_);
    auto *ib = new QHBoxLayout;
    auto *bImport = new QPushButton(QStringLiteral("Importar archivos…"));
    bImport->setObjectName(QStringLiteral("importarArchivos"));
    theme::setRole(bImport, theme::Role::Primary);
    auto *bZip = new QPushButton(QStringLiteral("Importar ZIP…"));
    ib->addWidget(bImport, 1);
    ib->addWidget(bZip, 1);
    ll->addLayout(ib);
    ll->addWidget(note(QStringLiteral(
        "Gerber y Excellon de KiCad, Eagle/Fusion, Proteus, EasyEDA u otros (sueltos o en un ZIP). También puede "
        "arrastrarlos a la ventana.")));
    sv->addWidget(gLayers);
    connect(bImport, &QPushButton::clicked, this, &MainWindow::chooseFiles);
    connect(bZip, &QPushButton::clicked, this, &MainWindow::chooseZip);

    theme::markExpert(transformPanel_);
    sv->addWidget(transformPanel_);

    auto *gFiles = new QGroupBox(QStringLiteral("Archivos importados"));
    theme::markExpert(gFiles);
    auto *fl = new QVBoxLayout(gFiles);
    fileTable_ = new QTableWidget(0, 6);
    fileTable_->setObjectName(QStringLiteral("tablaArchivos"));
    fileTable_->setHorizontalHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Formato"),
                                           QStringLiteral("Función"), QStringLiteral("Detección"),
                                           QStringLiteral("Avisos"), QStringLiteral("Errores")});
    auto *hh = fileTable_->horizontalHeader();
    hh->setSectionResizeMode(QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(0, QHeaderView::Interactive);
    fileTable_->setColumnWidth(0, 170);
    fileTable_->setWordWrap(false);
    fileTable_->setMinimumHeight(150);
    fileTable_->verticalHeader()->setVisible(false);
    fileTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fileTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fl->addWidget(fileTable_, 1);
    auto *fb = new QHBoxLayout;
    auto *bRemove = new QPushButton(QStringLiteral("Quitar seleccionado"));
    auto *bClear = new QPushButton(QStringLiteral("Quitar todo"));
    theme::setRole(bClear, theme::Role::Danger);
    fb->addWidget(bRemove);
    fb->addWidget(bClear);
    fl->addLayout(fb);
    sv->addWidget(gFiles);
    sv->addStretch(1);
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

    scroll->setWidget(side);
    scroll->setMinimumWidth(420);
    split->addWidget(scroll);
    split->addWidget(buildViewerPane());
    split->setStretchFactor(1, 1);
    split->setCollapsible(0, false);
    split->setSizes({430, 1000});
    return split;
}

QWidget *MainWindow::buildViewerPane()
{
    auto *viewBox = new QWidget;
    auto *vl = new QVBoxLayout(viewBox);
    vl->setContentsMargins(0, 0, 0, 0);
    vl->setSpacing(0);
    auto *tb = new QToolBar;
    tb->setIconSize(QSize(16, 16));
    tb->setToolButtonStyle(Qt::ToolButtonTextOnly);
    auto *viewGrp = new QActionGroup(tb);
    actViewTop_ = tb->addAction(QStringLiteral("Superior"));
    actViewBottom_ = tb->addAction(QStringLiteral("Inferior"));
    actView3D_ = tb->addAction(QStringLiteral("3D"));
    for (auto *a : {actViewTop_, actViewBottom_, actView3D_}) {
        a->setCheckable(true);
        viewGrp->addAction(a);
    }
    actViewTop_->setChecked(true);
    actViewTop_->setToolTip(QStringLiteral("Vista superior (2D)."));
    actViewBottom_->setToolTip(QStringLiteral("Vista inferior (2D), espejada como si se mirara la placa desde abajo."));
    actView3D_->setToolTip(QStringLiteral("Vista previa 3D con el espesor de la placa y ambas caras."));
    connect(actViewTop_, &QAction::triggered, this, [this] { setView(View::Top); });
    connect(actViewBottom_, &QAction::triggered, this, [this] { setView(View::Bottom); });
    connect(actView3D_, &QAction::triggered, this, [this] { setView(View::ThreeD); });
    tb->addSeparator();
    auto *actFit = tb->addAction(QStringLiteral("Ajustar a la vista"));
    actFit->setShortcut(QKeySequence(Qt::Key_F));
    actFit->setToolTip(QStringLiteral("Ajustar a las capas visibles (F). También: doble clic con el botón central."));
    tb->addSeparator();
    auto *grp = new QActionGroup(tb);
    auto *actPan = tb->addAction(QStringLiteral("Desplazar"));
    auto *actMeasure = tb->addAction(QStringLiteral("Medir"));
    for (auto *a : {actPan, actMeasure}) {
        a->setCheckable(true);
        grp->addAction(a);
    }
    actPan->setChecked(true);
    actPan->setToolTip(QStringLiteral("Arrastrar con el botón izquierdo o central para desplazar; rueda para zoom."));
    actMeasure->setToolTip(QStringLiteral("Clic en el punto inicial y clic en el final. Botón derecho o Esc para borrar."));
    actMeasure->setShortcut(QKeySequence(Qt::Key_M));
    tb->addSeparator();
    auto *actGrid = tb->addAction(QStringLiteral("Rejilla"));
    actGrid->setCheckable(true);
    actGrid->setChecked(true);
    auto *actArea = tb->addAction(QStringLiteral("Área de máquina"));
    actArea->setCheckable(true);
    actArea->setChecked(true);
    vl->addWidget(tb);
    viewStack_ = new QStackedWidget;
    viewStack_->addWidget(viewer_);
    viewStack_->addWidget(viewer3d_);
    vl->addWidget(viewStack_, 1);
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
    return viewBox;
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

CalibrationPage *MainWindow::calibrationPage() const
{
    return cncPage_ ? cncPage_->calibration() : nullptr;
}

void MainWindow::buildMenus()
{
    auto *mFile = menuBar()->addMenu(QStringLiteral("&Archivo"));
    mFile->addAction(QStringLiteral("Nuevo proyecto"), QKeySequence::New, this, &MainWindow::newProject);
    mFile->addAction(QStringLiteral("Abrir proyecto…"), QKeySequence::Open, this, &MainWindow::chooseOpenProject);
    mFile->addAction(QStringLiteral("Guardar proyecto"), QKeySequence::Save, this, &MainWindow::save);
    mFile->addAction(QStringLiteral("Guardar proyecto como…"), QKeySequence::SaveAs, this, &MainWindow::saveAs);
    mFile->addSeparator();
    actImport_ = mFile->addAction(QStringLiteral("Importar archivos de fabricación…"), QKeySequence(Qt::CTRL | Qt::Key_I), this, &MainWindow::chooseFiles);
    actImportZip_ = mFile->addAction(QStringLiteral("Importar ZIP…"), this, &MainWindow::chooseZip);
    mFile->addSeparator();
    mFile->addAction(QStringLiteral("Quitar todas las capas"), this, [this] { model_->clear(); });
    mFile->addSeparator();
    mFile->addAction(QStringLiteral("Salir"), QKeySequence::Quit, this, &QWidget::close);

    auto *mView = menuBar()->addMenu(QStringLiteral("&Ver"));
    mView->addAction(QStringLiteral("Ajustar a la vista"), viewer_, &PcbViewer::fitToContent);
    mView->addAction(QStringLiteral("Acercar"), QKeySequence::ZoomIn, this, [this] { viewer_->zoomBy(1.25); });
    mView->addAction(QStringLiteral("Alejar"), QKeySequence::ZoomOut, this, [this] { viewer_->zoomBy(1 / 1.25); });
    mView->addSeparator();
    actDark_ = mView->addAction(QStringLiteral("Tema oscuro"));
    actDark_->setObjectName(QStringLiteral("temaOscuro"));
    actDark_->setCheckable(true);
    actDark_->setChecked(theme::current() == theme::Mode::Dark);
    connect(actDark_, &QAction::toggled, this, &MainWindow::setThemeMode);
    auto *actExpert = mView->addAction(QStringLiteral("Modo experto"));
    actExpert->setCheckable(true);
    connect(actExpert, &QAction::toggled, this, &MainWindow::setExpertMode);
    connect(btnExpert_, &QPushButton::toggled, actExpert, [actExpert](bool on) {
        if (actExpert->isChecked() != on)
            actExpert->setChecked(on);
    });
    mView->addSeparator();
    for (int i = 0; i < tabButtons_.size(); ++i)
        mView->addAction(tabButtons_[i]->text(), QKeySequence(Qt::CTRL | static_cast<Qt::Key>(Qt::Key_1 + i)), this,
                         [this, i] { showTab(static_cast<Tab>(i)); });

    auto *mTools = menuBar()->addMenu(QStringLiteral("&Herramientas"));
    mTools->addAction(QStringLiteral("Biblioteca de herramientas…"), this, &MainWindow::openToolLibrary);

    auto *mMachine = menuBar()->addMenu(QStringLiteral("&Máquina"));
    mMachine->addAction(QStringLiteral("Perfiles de máquina…"), this, &MainWindow::openMachineDialog);
    mMachine->addAction(QStringLiteral("Ubicación de los perfiles"), this, [this] {
        QMessageBox::information(this, QStringLiteral("Perfiles de máquina"),
                                 QStringLiteral("Los perfiles se guardan como JSON en:\n%1").arg(store_->directory()));
    });

    auto *mHelp = menuBar()->addMenu(QStringLiteral("A&yuda"));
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
}

// ---------------------------------------------------------------------------
void MainWindow::chooseFiles()
{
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
    if (watcher_.isRunning()) {
        pendingPaths_ << paths;
        return;
    }
    actImport_->setEnabled(false);
    actImportZip_->setEnabled(false);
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
    viewer_->setMachine(p);
    boardPanel_->setMachine(p);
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
    expert_ = expert;
    (expert ? btnExpert_ : btnSimple_)->setChecked(true);
    for (auto *b : {btnSimple_, btnExpert_}) {   // el estado marcado cambia el estilo
        b->style()->unpolish(b);
        b->style()->polish(b);
        b->update();
    }
    theme::applyExpertMode(this, expert);
    if (opsPage_)
        opsPage_->setSimpleMode(!expert);
    QSettings().setValue(QStringLiteral("interfaz/experto"), expert);
}

void MainWindow::setThemeMode(bool dark)
{
    const auto m = dark ? theme::Mode::Dark : theme::Mode::Light;
    theme::apply(*qApp, m);
    theme::save(m);
    if (actDark_)
        actDark_->setChecked(dark);
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
}

void MainWindow::openSendDialog()
{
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
    if (!maybeSave()) {
        e->ignore();
        return;
    }
    QSettings s;
    s.setValue(QStringLiteral("ventana/geometria"), saveGeometry());
    s.setValue(QStringLiteral("ventana/estado"), saveState());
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

void MainWindow::newProject()
{
    if (!maybeSave())
        return;
    model_->reset({}, board::BoardSetup{});
    model_->setFilePath({});
    messages_->clear();
    updateTitle();
    showTab(TabPrepare);
}

void MainWindow::chooseOpenProject()
{
    if (!maybeSave())
        return;
    QSettings s;
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir proyecto"),
                                                   s.value(QStringLiteral("rutas/proyectos")).toString(),
                                                   QStringLiteral("Proyecto Adza (*.adza)"));
    if (f.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/proyectos"), QFileInfo(f).absolutePath());
    openProject(f);
}

bool MainWindow::openProject(const QString &path)
{
    QApplication::setOverrideCursor(Qt::BusyCursor);
    const ProjectLoadResult r = loadProject(path);
    QApplication::restoreOverrideCursor();
    if (!r.ok) {
        QMessageBox::warning(this, QStringLiteral("Abrir proyecto"), r.error);
        return false;
    }
    messages_->clear();
    messages_->addMessages(r.messages);
    model_->reset(r.layers, r.board, r.placement, r.operations, r.sequence, r.calibration);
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
    return true;
}

bool MainWindow::saveProjectAs(const QString &path)
{
    QString err;
    if (!saveProject(path, *model_, QString::fromStdString(machine_.name), &err)) {
        QMessageBox::warning(this, QStringLiteral("Guardar proyecto"), err);
        return false;
    }
    model_->setFilePath(path);
    model_->setModified(false);
    updateTitle();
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

} // namespace adza::app
