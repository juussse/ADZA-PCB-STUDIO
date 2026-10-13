// SPDX-License-Identifier: MIT
#include "MainWindow.h"

#include "BoardSetupPanel.h"
#include "CenterFrameTool.h"
#include "LayerPanel.h"
#include "MachineProfileDialog.h"
#include "MessagesPanel.h"
#include "PcbViewer.h"
#include "PcbViewer3D.h"
#include "ToolLibraryDialog.h"
#include "services/ProjectFile.h"
#include "services/ToolLibraryStore.h"
#include "services/MachineProfileStore.h"
#include "services/ProjectModel.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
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

    tabs_ = new QTabWidget;
    tabs_->setDocumentMode(true);
    viewer_ = new PcbViewer(model_);
    viewer3d_ = new PcbViewer3D(model_);
    layerPanel_ = new LayerPanel(model_);
    boardPanel_ = new BoardSetupPanel(model_);

    tabs_->addTab(buildProjectPage(), QStringLiteral("Proyecto"));
    tabs_->addTab(buildPreviewPage(), QStringLiteral("Previsualización"));
    tabs_->addTab(buildOperationsPage(), QStringLiteral("Operaciones"));
    tabs_->addTab(buildCalibrationPage(), QStringLiteral("Calibración"));
    tabs_->addTab(buildPlaceholder(
                      QStringLiteral("Simulación"), QStringLiteral("Etapa E"),
                      QStringLiteral("Simulación previa de las trayectorias (rápidos, cortes, profundidades, "
                                     "tiempo estimado) y seguimiento durante el mecanizado.<br><br>"
                                     "Recuerde: una simulación geométrica no demuestra que el material se haya "
                                     "retirado realmente.")),
                  QStringLiteral("Simulación"));
    tabs_->addTab(buildPlaceholder(
                      QStringLiteral("Control CNC"), QStringLiteral("Etapa G"),
                      QStringLiteral("Conexión serie con GRBL 1.1, estado, movimientos manuales, envío supervisado "
                                     "de G-code con confirmación previa, pausa, reanudación y cancelación.<br><br>"
                                     "<b>Seguridad:</b> una parada por software nunca sustituye al paro de "
                                     "emergencia físico de la máquina. Téngalo siempre al alcance.<br><br>"
                                     "La aplicación todavía no se comunica con la máquina.")),
                  QStringLiteral("Control CNC"));
    setCentralWidget(tabs_);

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
QWidget *MainWindow::buildProjectPage()
{
    auto *page = new QWidget;
    auto *lay = new QHBoxLayout(page);

    // Archivos
    auto *gFiles = new QGroupBox(QStringLiteral("Archivos de fabricación"));
    auto *fl = new QVBoxLayout(gFiles);
    fl->addWidget(note(QStringLiteral(
        "Importe los Gerber y Excellon generados por KiCad, Eagle/Fusion, Proteus, EasyEDA u otros (sueltos o en "
        "un ZIP). También puede arrastrarlos a la ventana. Revise la función detectada de cada capa: las marcadas "
        "con ⚠ deben asignarse manualmente en <i>Previsualización</i>.")));
    fileTable_ = new QTableWidget(0, 6);
    fileTable_->setObjectName(QStringLiteral("tablaArchivos"));
    fileTable_->setHorizontalHeaderLabels({QStringLiteral("Archivo"), QStringLiteral("Formato"),
                                           QStringLiteral("Función"), QStringLiteral("Detección"),
                                           QStringLiteral("Avisos"), QStringLiteral("Errores")});
    auto *hh = fileTable_->horizontalHeader();
    hh->setSectionResizeMode(QHeaderView::ResizeToContents);
    hh->setSectionResizeMode(0, QHeaderView::Interactive);
    hh->setSectionResizeMode(3, QHeaderView::Stretch);
    fileTable_->setColumnWidth(0, 260);
    fileTable_->setWordWrap(false);
    fileTable_->verticalHeader()->setVisible(false);
    fileTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    fileTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fl->addWidget(fileTable_, 1);
    auto *fb = new QHBoxLayout;
    auto *bImport = new QPushButton(QStringLiteral("Importar archivos…"));
    auto *bZip = new QPushButton(QStringLiteral("Importar ZIP…"));
    auto *bRemove = new QPushButton(QStringLiteral("Quitar seleccionado"));
    auto *bClear = new QPushButton(QStringLiteral("Quitar todo"));
    fb->addWidget(bImport);
    fb->addWidget(bZip);
    fb->addStretch();
    fb->addWidget(bRemove);
    fb->addWidget(bClear);
    fl->addLayout(fb);
    lay->addWidget(gFiles, 3);

    connect(bImport, &QPushButton::clicked, this, &MainWindow::chooseFiles);
    connect(bZip, &QPushButton::clicked, this, &MainWindow::chooseZip);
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

    // Columna derecha: máquina y material
    auto *right = new QVBoxLayout;
    auto *gMachine = new QGroupBox(QStringLiteral("Máquina"));
    auto *ml = new QVBoxLayout(gMachine);
    machineCombo_ = new QComboBox;
    machineSummary_ = new QLabel;
    machineSummary_->setWordWrap(true);
    machineSummary_->setTextFormat(Qt::RichText);
    auto *bMachines = new QPushButton(QStringLiteral("Gestionar máquinas…"));
    ml->addWidget(new QLabel(QStringLiteral("Máquina activa:")));
    ml->addWidget(machineCombo_);
    ml->addWidget(machineSummary_);
    ml->addWidget(bMachines);
    right->addWidget(gMachine);
    connect(bMachines, &QPushButton::clicked, this, &MainWindow::openMachineDialog);
    connect(machineCombo_, &QComboBox::activated, this,
            [this](int i) { setActiveMachine(machineCombo_->itemText(i)); });

    right->addWidget(boardPanel_);
    right->addStretch();
    lay->addLayout(right, 2);
    return page;
}

QWidget *MainWindow::buildPreviewPage()
{
    auto *split = new QSplitter;
    split->addWidget(layerPanel_);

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
    split->addWidget(viewBox);
    split->setStretchFactor(1, 1);
    split->setSizes({330, 1000});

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
    return split;
}

QWidget *MainWindow::buildPlaceholder(const QString &title, const QString &stage, const QString &body)
{
    auto *w = new QWidget;
    auto *l = new QVBoxLayout(w);
    l->setContentsMargins(40, 40, 40, 40);
    auto *t = new QLabel(QStringLiteral("<h2>%1</h2><p style='color:#888'>Pendiente — %2</p>").arg(title, stage));
    l->addWidget(t);
    auto *b = note(body);
    b->setMaximumWidth(760);
    l->addWidget(b);
    l->addStretch();
    return w;
}

QWidget *MainWindow::buildCalibrationPage()
{
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    auto *left = buildPlaceholder(
        QStringLiteral("Calibración"), QStringLiteral("Etapa F"),
        QStringLiteral("Registro de la placa con fiduciales (método recomendado: 3–4 agujeros pasantes medidos "
                       "con la sonda 3D y ajuste de círculo), con bordes como prealineación o alternativa, y mapa "
                       "de alturas con la sonda de continuidad o la 3D.<br><br>"
                       "A la derecha se conserva el panel «Centrar marco» del prototipo original como vista previa "
                       "de la interfaz: está <b>desactivado</b> porque todavía no mide nada y necesita la conexión "
                       "con la CNC."));
    l->addWidget(left, 2);
    auto *legacy = new QGroupBox(QStringLiteral("Centrar marco (vista previa, sin funcionalidad)"));
    auto *ll = new QVBoxLayout(legacy);
    auto *cft = new CenterFrameTool;
    cft->setEnabled(false);
    ll->addWidget(cft);
    legacy->setMaximumWidth(330);
    l->addWidget(legacy, 1);
    return w;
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
                           "placa y material, biblioteca de herramientas y perfiles de máquina. Las operaciones "
                           "CAM, la simulación, la calibración y el control de la CNC aún no están implementados.</p>")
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
        tabs_->setCurrentIndex(TabPreview);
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
    tabs_->setCurrentIndex(t);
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
    auto *w = new QWidget;
    auto *l = new QHBoxLayout(w);
    auto *left = buildPlaceholder(
        QStringLiteral("Operaciones CAM"), QStringLiteral("siguiente entrega (Etapa D2)"),
        QStringLiteral("Aquí se crearán las operaciones de aislamiento de pistas, vaciado de cobre, perforación, "
                       "contorneado y grabado láser, cada una con su herramienta de la biblioteca, validando la "
                       "envolvente real de la herramienta frente al material y al área de mecanizado.<br><br>"
                       "Todavía no hay ninguna operación implementada. La biblioteca de herramientas sí está "
                       "disponible y se guarda para todos los proyectos."));
    l->addWidget(left, 3);
    auto *g = new QGroupBox(QStringLiteral("Biblioteca de herramientas"));
    auto *gl = new QVBoxLayout(g);
    toolSummary_ = new QTreeWidget;
    toolSummary_->setHeaderLabels({QStringLiteral("Herramienta"), QStringLiteral("Ancho"), QStringLiteral("Avance")});
    toolSummary_->setRootIsDecorated(false);
    gl->addWidget(toolSummary_, 1);
    auto *b = new QPushButton(QStringLiteral("Editar biblioteca…"));
    connect(b, &QPushButton::clicked, this, &MainWindow::openToolLibrary);
    gl->addWidget(b);
    l->addWidget(g, 2);
    return w;
}

void MainWindow::refreshToolSummary()
{
    toolSummary_->clear();
    QString err;
    const auto lib = toolStore_->load(&err);
    if (!err.isEmpty())
        messages_->addMessage(Severity::Warning, QStringLiteral("Herramientas"), err);
    for (const auto &t : lib) {
        auto *it = new QTreeWidgetItem(toolSummary_);
        it->setText(0, QStringLiteral("%1 · %2").arg(QString::fromUtf8(tools::toolTypeName(t.type)),
                                                     QString::fromStdString(t.name)));
        it->setText(1, QStringLiteral("%1 mm").arg(t.defaultWidth(), 0, 'f', 3));
        it->setText(2, QStringLiteral("%1 mm/min").arg(t.feedXY, 0, 'f', 0));
        if (hasErrors(tools::validate(t, &machine_))) {
            it->setForeground(0, QColor(192, 57, 43));
            it->setToolTip(0, QStringLiteral("La herramienta no es válida para la máquina activa"));
        }
    }
    toolSummary_->resizeColumnToContents(0);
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
    tabs_->setCurrentIndex(TabProject);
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
    model_->reset(r.layers, r.board);
    model_->setFilePath(path);
    model_->setModified(false);
    if (!r.machineName.isEmpty() && r.machineName != QString::fromStdString(machine_.name))
        messages_->addMessage(Severity::Info, QFileInfo(path).fileName(),
                              QStringLiteral("El proyecto se guardó con la máquina «%1»; la activa es «%2».")
                                  .arg(r.machineName, QString::fromStdString(machine_.name)));
    viewer_->fitToContent();
    viewer3d_->fitToBoard();
    updateTitle();
    tabs_->setCurrentIndex(TabPreview);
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
