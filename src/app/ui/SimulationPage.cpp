// SPDX-License-Identifier: MIT
#include "SimulationPage.h"

#include "SimulationView.h"
#include "Controls.h"
#include "Theme.h"
#include "Icons.h"
#include "SafetyDialogs.h"
#include "ToolChangeDialog.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QTextBlock>
#include <QVBoxLayout>
#include <QButtonGroup>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>

namespace adza::app {

namespace {
QString hms(double s)
{
    const long v = std::lround(std::max(0.0, s));
    return QStringLiteral("%1:%2:%3")
        .arg(v / 3600)
        .arg((v % 3600) / 60, 2, 10, QLatin1Char('0'))
        .arg(v % 60, 2, 10, QLatin1Char('0'));
}

gcode::MotionLimits limitsOf(const machine::MachineProfile &m)
{
    gcode::MotionLimits l;
    l.maxRateXY = m.maxFeedXY;
    l.maxRateZ = m.maxFeedZ;
    l.accelXY = m.accelXY;
    l.accelZ = m.accelZ;
    l.junctionDeviation = m.junctionDeviation;
    return l;
}

constexpr int kSliderSteps = 10000;
} // namespace

SimulationPage::SimulationPage(MachineFn machine, StockFn stock, QWidget *parent)
    : QWidget(parent), machine_(std::move(machine)), stock_(std::move(stock))
{
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    // --- Visor a pantalla completa, con controles superpuestos -----------------------
    auto *area = new QWidget;
    auto *al = new QVBoxLayout(area);
    al->setContentsMargins(0, 0, 0, 0);
    view_ = new SimulationView;
    al->addWidget(view_);
    root->addWidget(area, 1);

    // Píldora del programa (arriba a la izquierda)
    auto *pill = new QFrame(area);
    pill->setObjectName(QStringLiteral("pildoraVisor"));
    auto *pl = new QHBoxLayout(pill);
    pl->setContentsMargins(8, 5, 6, 5);
    pl->setSpacing(4);
    auto *pIcon = new QLabel;
    pIcon->setPixmap(icons::pixmap(QStringLiteral("file"), 16));
    pl->addWidget(pIcon);
    fileCombo_ = new QComboBox;
    fileCombo_->setMinimumWidth(300);
    fileCombo_->setObjectName(QStringLiteral("archivoSimulacion"));
    pl->addWidget(fileCombo_);
    auto overlayBtn = [](const QString &icon, const QString &tip) {
        auto *b = new QToolButton;
        b->setIcon(icons::icon(icon));
        b->setIconSize(QSize(18, 18));
        b->setToolTip(tip);
        return b;
    };
    auto *btnReload = overlayBtn(QStringLiteral("refresh"),
                                 QStringLiteral("Generar desde la secuencia: vuelve a generar el G-code con la secuencia "
                                                "actual de la pestaña Operaciones."));
    btnReload->setObjectName(QStringLiteral("recargarSimulacion"));
    auto *btnOpen = overlayBtn(QStringLiteral("folder"), QStringLiteral("Abrir G-code…: valida y simula un archivo cualquiera."));
    pl->addWidget(btnReload);
    pl->addWidget(btnOpen);
    pill->adjustSize();
    pill->move(12, 12);

    // Barra vertical de vista (izquierda)
    auto *vbar = new QFrame(area);
    vbar->setObjectName(QStringLiteral("pildoraVisor"));
    auto *vl = new QVBoxLayout(vbar);
    vl->setContentsMargins(4, 6, 4, 6);
    vl->setSpacing(2);
    auto *btnPlan = overlayBtn(QStringLiteral("grid"), QStringLiteral("Vista en planta"));
    auto *btn3D = overlayBtn(QStringLiteral("cube"), QStringLiteral("Vista 3D"));
    auto *btnFollow = overlayBtn(QStringLiteral("follow"), QStringLiteral("Seguir la herramienta (3D)"));
    auto *btnFit = overlayBtn(QStringLiteral("fit"), QStringLiteral("Ajustar a la vista"));
    auto *btnCode = overlayBtn(QStringLiteral("code"), QStringLiteral("Mostrar u ocultar la ventana del G-code"));
    btnCode->setObjectName(QStringLiteral("mostrarGcode"));
    btnPlan->setObjectName(QStringLiteral("vistaPlanta"));
    btn3D->setObjectName(QStringLiteral("vista3D"));
    for (auto *b : {btnPlan, btn3D, btnFollow, btnCode})
        b->setCheckable(true);
    auto *viewGroup = new QButtonGroup(this);
    viewGroup->addButton(btnPlan);
    viewGroup->addButton(btn3D);
    btnPlan->setChecked(true);
    btnCode->setChecked(true);
    for (auto *b : {btnPlan, btn3D, btnFollow, btnFit, btnCode})
        vl->addWidget(b);
    vbar->adjustSize();
    vbar->move(12, 12 + pill->height() + 10);
    view_->setViewCubeOrigin(QPointF(12 + vbar->width() + 10, 12 + pill->height() + 10));

    // --- Ventana flotante: G-code, datos de la línea, archivos y opciones --------------
    codePanel_ = new FloatingPanel(QStringLiteral("G-code"), QStringLiteral("code"), true, area);
    auto *panelBody = new QWidget;
    auto *pb = new QVBoxLayout(panelBody);
    pb->setContentsMargins(10, 8, 10, 10);
    pb->setSpacing(8);
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(2);
    QFont mono(QStringLiteral("monospace"));
    mono.setStyleHint(QFont::Monospace);
    const QStringList keys = {QStringLiteral("Línea"), QStringLiteral("Movimiento"), QStringLiteral("X"),
                              QStringLiteral("Y"), QStringLiteral("Z"), QStringLiteral("Avance"),
                              QStringLiteral("Husillo"), QStringLiteral("Herramienta")};
    for (int i = 0; i < keys.size(); ++i) {
        auto *k = new QLabel(keys[i]);
        k->setObjectName(QStringLiteral("textoSecundario"));
        auto *v = new QLabel(QStringLiteral("—"));
        v->setFont(mono);
        v->setTextInteractionFlags(Qt::TextSelectableByMouse);
        QFont fb = mono;
        fb.setBold(true);
        v->setFont(fb);
        v->setObjectName(QStringLiteral("dato_%1").arg(i));
        if (i == 7) {
            v->setWordWrap(true);
            grid->addWidget(k, 4, 0);
            grid->addWidget(v, 4, 1, 1, 3);
        } else {
            // Cambian en cada fotograma: aisladas para no recolocar la ventana
            static const char *samples[] = {"000000", "Rápido (G0)", "-0000.000", "-0000.000", "-0000.000",
                                            "00000 mm/min", "láser S00000"};
            grid->addWidget(k, i / 2, (i % 2) * 2);
            grid->addWidget(new GeometryShield(v, QString::fromUtf8(samples[i])), i / 2, (i % 2) * 2 + 1);
        }
        lineInfo_.push_back(v);
    }
    grid->setColumnStretch(1, 1);
    grid->setColumnStretch(3, 1);
    pb->addLayout(grid);

    auto *tabs = new QTabWidget;
    tabs->setObjectName(QStringLiteral("pestanasGcode"));
    code_ = new QPlainTextEdit;
    code_->setReadOnly(true);
    code_->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont codeFont = mono;
    codeFont.setPointSizeF(9);
    code_->setFont(codeFont);
    code_->setMinimumHeight(300);
    tabs->addTab(code_, QStringLiteral("G-code"));

    auto *filesTab = new QWidget;
    auto *ft = new QVBoxLayout(filesTab);
    ft->setContentsMargins(6, 6, 6, 6);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setTextFormat(Qt::RichText);
    info_->setObjectName(QStringLiteral("resumenSimulacion"));
    ft->addWidget(info_);
    events_ = new QListWidget;
    events_->setObjectName(QStringLiteral("archivosTrabajo"));
    events_->setToolTip(QStringLiteral("Archivos del trabajo, en orden (clic para ver)"));
    ft->addWidget(events_, 1);
    diag_ = new QLabel;
    diag_->setWordWrap(true);
    diag_->setTextFormat(Qt::RichText);
    diag_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    diag_->setObjectName(QStringLiteral("diagnosticoSimulacion"));
    ft->addWidget(diag_);
    tabs->addTab(filesTab, QStringLiteral("Archivos"));

    auto *optTab = new QWidget;
    auto *of = new QFormLayout(optTab);
    removal_ = new QCheckBox(QStringLiteral("Arranque de material"));
    removal_->setChecked(true);
    removal_->setObjectName(QStringLiteral("arranqueMaterial"));
    removal_->setToolTip(QStringLiteral("Rebaja la placa con la forma de cada herramienta a medida que avanza la\n"
                                        "simulación, para ver cómo quedaría (los archivos anteriores ya aparecen hechos)."));
    paths_ = new QCheckBox(QStringLiteral("Trayectorias"));
    paths_->setChecked(false);   // con el arranque de material, la placa ya muestra el avance
    auto *rapids = new QCheckBox(QStringLiteral("Movimientos rápidos"));
    rapids->setChecked(true);
    zScale_ = new QDoubleSpinBox;
    zScale_->setRange(1, 100);
    zScale_->setDecimals(0);
    zScale_->setValue(10);
    zScale_->setPrefix(QStringLiteral("×"));
    zScale_->setToolTip(QStringLiteral("En 3D, multiplica las profundidades bajo la superficie para que se aprecien\n"
                                       "(0,1 mm es muy poco). La altura sobre la placa se dibuja a escala real."));
    camera_ = new QComboBox;
    camera_->addItem(QStringLiteral("Estándar"));
    camera_->addItem(QStringLiteral("Seguir la herramienta"));
    camera_->setObjectName(QStringLiteral("camaraSimulacion"));
    camera_->setToolTip(QStringLiteral("«Seguir la herramienta»: la cámara acompaña a la herramienta; los giros y\n"
                                       "desplazamientos con el ratón son relativos a ella."));
    of->addRow(removal_);
    of->addRow(paths_);
    of->addRow(rapids);
    of->addRow(QStringLiteral("Exagerar profundidad:"), zScale_);
    of->addRow(QStringLiteral("Cámara:"), camera_);
    tabs->addTab(optTab, QStringLiteral("Vista"));
    pb->addWidget(tabs, 1);
    codePanel_->setContent(panelBody);
    codePanel_->resize(400, 560);

    // --- Barra inferior: línea de tiempo por operación y reproducción ------------------
    auto *transport = new QWidget;
    transport->setObjectName(QStringLiteral("barraHerramientas"));
    transport->setAttribute(Qt::WA_StyledBackground, true);
    auto *tv = new QVBoxLayout(transport);
    tv->setContentsMargins(12, 8, 12, 8);
    tv->setSpacing(6);
    timeline_ = new JobTimeline;
    timeline_->setObjectName(QStringLiteral("lineaTiempo"));
    tv->addWidget(timeline_);
    auto *bar = new QHBoxLayout;
    btnRestart_ = new QPushButton(icons::icon(QStringLiteral("prev")), QString());
    btnRestart_->setToolTip(QStringLiteral("Volver al principio"));
    btnPlay_ = new QPushButton(icons::icon(QStringLiteral("play"), Qt::white), QStringLiteral("Reproducir"));
    btnPlay_->setObjectName(QStringLiteral("reproducir"));
    theme::setRole(btnPlay_, theme::Role::Primary);
    btnNextPause_ = new QPushButton(icons::icon(QStringLiteral("next")), QString());
    btnNextPause_->setToolTip(QStringLiteral("Siguiente archivo"));
    btnRehearse_ = new QPushButton(icons::icon(QStringLiteral("check")), QStringLiteral("Ensayo completo"));
    btnRehearse_->setObjectName(QStringLiteral("ensayarTrabajo"));
    btnRehearse_->setToolTip(QStringLiteral(
        "Ensayar el trabajo completo: reproduce todos los archivos en orden. Antes de empezar se muestra la lista\n"
        "de seguridad y, entre archivos, la ventana de cambio de herramienta con una máquina simulada."));
    speed_ = new QComboBox;
    for (int sp : {1, 2, 5, 10, 25, 50, 100, 250, 1000})
        speed_->addItem(QStringLiteral("×%1").arg(sp), sp);
    speed_->setCurrentIndex(speed_->findData(25));
    speed_->setToolTip(QStringLiteral("Velocidad de la reproducción respecto al tiempo real estimado"));
    speed_->setObjectName(QStringLiteral("velocidadSimulacion"));
    slider_ = new QSlider(Qt::Horizontal);
    slider_->setRange(0, kSliderSteps);
    slider_->setVisible(false);   // la línea de tiempo del trabajo hace de barra de posición
    timeLabel_ = new QLabel(QStringLiteral("0:00:00 / 0:00:00"));
    timeLabel_->setFont(mono);
    status_ = new QLabel;
    status_->setTextFormat(Qt::AutoText);   // texto plano casi siempre (sin documento de texto enriquecido)
    status_->setObjectName(QStringLiteral("estadoSimulacion"));
    status_->setMinimumWidth(10);
    status_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(btnRestart_);
    bar->addWidget(btnPlay_);
    bar->addWidget(btnNextPause_);
    bar->addSpacing(8);
    bar->addWidget(new GeometryShield(timeLabel_, QStringLiteral("00:00:00 / 00:00:00")));
    bar->addSpacing(12);
    bar->addWidget(new GeometryShield(status_, QString()), 1);
    bar->addWidget(slider_);
    bar->addWidget(new QLabel(QStringLiteral("Velocidad")));
    bar->addWidget(speed_);
    bar->addWidget(btnRehearse_);
    tv->addLayout(bar);
    root->addWidget(transport);

    connect(btnCode, &QToolButton::toggled, this, [this](bool on) {
        codePanel_->setVisible(on);
        if (on)
            codePanel_->raise();
    });
    connect(codePanel_, &FloatingPanel::closed, this, [btnCode] { btnCode->setChecked(false); });
    connect(btnFollow, &QToolButton::toggled, this, [this, btn3D](bool on) {
        if (on)
            btn3D->click();
        camera_->setCurrentIndex(on ? 1 : 0);
    });
    connect(camera_, &QComboBox::currentIndexChanged, this, [btnFollow](int i) {
        QSignalBlocker b(btnFollow);
        btnFollow->setChecked(i == 1);
    });
    codePanel_->placeAt(Qt::TopRightCorner);

    timer_.setInterval(16);   // ~60 fotogramas por segundo (el avance usa el tiempo real transcurrido)
    connect(&timer_, &QTimer::timeout, this, &SimulationPage::tick);
    connect(btnPlay_, &QPushButton::clicked, this, [this] { isPlaying() ? pause() : play(); });
    connect(btnRestart_, &QPushButton::clicked, this, [this] {
        pause();
        seek(0);
    });
    connect(btnNextPause_, &QPushButton::clicked, this, [this] {
        if (current_ + 1 < fileCount())
            selectFile(current_ + 1);
    });
    connect(btnRehearse_, &QPushButton::clicked, this, &SimulationPage::startRehearsal);
    connect(slider_, &QSlider::sliderMoved, this, [this](int v) { seek(totalTime() * v / kSliderSteps); });
    connect(timeline_, &JobTimeline::seekRequested, this, [this](int file, double secs) {
        if (file != current_) {
            rehearsal_ = false;
            pause();
            selectFile(file);
        }
        seek(secs);
    });
    connect(fileCombo_, &QComboBox::activated, this, [this](int i) {
        rehearsal_ = false;
        selectFile(i);
    });
    connect(btnReload, &QToolButton::clicked, this, &SimulationPage::reloadRequested);
    connect(btnOpen, &QToolButton::clicked, this, &SimulationPage::openFile);
    connect(btnPlan, &QToolButton::toggled, this, [this](bool on) {
        if (on)
            view_->setMode(SimulationView::Mode::Plan);
    });
    connect(btn3D, &QToolButton::toggled, this, [this](bool on) {
        if (on)
            view_->setMode(SimulationView::Mode::ThreeD);
    });
    view_->setZScale(zScale_->value());
    connect(zScale_, &QDoubleSpinBox::valueChanged, view_, &SimulationView::setZScale);
    connect(rapids, &QCheckBox::toggled, view_, &SimulationView::setShowRapids);
    view_->setShowPaths(paths_->isChecked());
    connect(paths_, &QCheckBox::toggled, view_, &SimulationView::setShowPaths);
    connect(removal_, &QCheckBox::toggled, view_, &SimulationView::setMaterialRemoval);
    connect(camera_, &QComboBox::currentIndexChanged, this, [this](int i) {
        view_->setCameraMode(i == 1 ? SimulationView::CameraMode::FollowTool : SimulationView::CameraMode::Standard);
    });
    connect(btnFit, &QToolButton::clicked, view_, &SimulationView::fit);
    connect(events_, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        const int i = it->data(Qt::UserRole).toInt();
        if (i >= 0 && i != current_) {
            rehearsal_ = false;
            selectFile(i);
        }
    });
    simLink_ = new SimulatedMachineLink(this);
    selectFile(-1);
}

void SimulationPage::pushJobToView()
{
    const Stock st = stock_();
    SimBoard b;
    b.width = st.width;
    b.height = st.height;
    b.thickness = st.thickness;
    b.copper = st.copper;
    b.flip = st.flip;
    b.copperOnTop = st.doubleSided || st.copperOnTopSide;
    b.copperOnBottom = st.doubleSided || !st.copperOnTopSide;
    std::vector<SimFile> job;
    for (size_t i = 0; i < files_.size(); ++i) {
        SimFile f;
        f.prog = i < progs_.size() ? progs_[i] : nullptr;
        f.tool = files_[i].tool;
        f.hasTool = files_[i].hasTool;
        f.side = files_[i].side;
        job.push_back(f);
    }
    view_->setJob(job, current_, b);
}

int SimulationPage::fileCount() const
{
    return static_cast<int>(files_.size());
}

double SimulationPage::totalTime() const
{
    return prog_ ? prog_->totalSeconds : 0.0;
}

void SimulationPage::loadFiles(const std::vector<cam::GcodeFile> &files)
{
    rehearsal_ = false;
    files_ = files;
    progs_.clear();
    for (const auto &f : files_)
        progs_.push_back(std::make_shared<gcode::Program>(gcode::parseProgram(f.text, limitsOf(machine_()))));
    fileCombo_->clear();
    for (const auto &f : files)
        fileCombo_->addItem(QStringLiteral("%1 — %2").arg(QString::fromStdString(f.name), QString::fromStdString(f.title)));
    refreshFileList();
    selectFile(files_.empty() ? -1 : 0);
}

void SimulationPage::loadText(const QString &name, const std::string &text)
{
    rehearsal_ = false;
    cam::GcodeFile f;
    f.name = name.toStdString();
    f.title = "Archivo externo";
    f.text = text;
    files_ = {f};
    progs_ = {std::make_shared<gcode::Program>(gcode::parseProgram(f.text, limitsOf(machine_())))};
    fileCombo_->clear();
    fileCombo_->addItem(name);
    refreshFileList();
    selectFile(0);
}

void SimulationPage::refreshFileList()
{
    events_->clear();
    for (size_t i = 0; i < files_.size(); ++i) {
        const auto &f = files_[i];
        if (!f.beforeRunning.empty()) {
            auto *p = new QListWidgetItem(QStringLiteral("      Pausa: %1").arg(QString::fromStdString(f.beforeRunning)));
            p->setForeground(QColor(140, 85, 0));
            p->setData(Qt::UserRole, static_cast<int>(i));
            p->setToolTip(QString::fromStdString(f.beforeRunning));
            events_->addItem(p);
        }
        auto *it = new QListWidgetItem(QStringLiteral("%1. %2 · %3%4")
                                           .arg(i + 1)
                                           .arg(QString::fromStdString(f.name))
                                           .arg(QString::fromStdString(f.firstTool.empty() ? f.title : f.firstTool))
                                           .arg(f.estimatedSeconds > 0
                                                    ? QStringLiteral(" · ") + QString::fromStdString(gcode::formatDuration(f.estimatedSeconds))
                                                    : QString()));
        it->setData(Qt::UserRole, static_cast<int>(i));
        if (static_cast<int>(i) == current_) {
            QFont fb = it->font();
            fb.setBold(true);
            it->setFont(fb);
            it->setBackground(theme::track());
        }
        events_->addItem(it);
    }
    refreshTimeline();
}

void SimulationPage::refreshTimeline()
{
    std::vector<JobTimeline::Segment> segs;
    for (size_t i = 0; i < files_.size(); ++i) {
        JobTimeline::Segment sg;
        sg.seconds = i < progs_.size() && progs_[i] ? progs_[i]->totalSeconds : files_[i].estimatedSeconds;
        sg.label = QString::fromStdString(files_[i].firstTool.empty() ? files_[i].title : files_[i].firstTool);
        sg.toolChange = files_[i].toolChange;
        sg.sideChange = files_[i].sideChange;
        if (files_[i].hasOperation)
            sg.color = operationAccent(files_[i].operation);
        segs.push_back(sg);
    }
    timeline_->setSegments(segs);
    timeline_->setPosition(current_, t_);
}

bool SimulationPage::confirmStart(int index)
{
    if (index < 0 || index >= fileCount())
        return false;
    const auto &f = files_[static_cast<size_t>(index)];
    if (popup::automaticAnswers()) {
        popup::lastMessages() << QStringLiteral("Lista de seguridad: ") + QString::fromStdString(f.name);
        return true;
    }
    SafetyChecklistDialog dlg(f, fileUsesLaser(f), true, this);
    return dlg.exec() == QDialog::Accepted;
}

void SimulationPage::startRehearsal()
{
    if (files_.empty())
        return;
    pause();
    selectFile(0);
    if (!confirmStart(0))
        return;
    rehearsal_ = true;
    play();
}

void SimulationPage::onFileFinished()
{
    if (!rehearsal_) {
        if (current_ + 1 < fileCount())
            popup::info(this, QStringLiteral("Fin del archivo"),
                        QStringLiteral("Terminó «%1». El siguiente es «%2»: use «Ensayar el trabajo completo» para "
                                       "repasar también los cambios de herramienta.")
                            .arg(QString::fromStdString(files_[static_cast<size_t>(current_)].name),
                                 QString::fromStdString(files_[static_cast<size_t>(current_ + 1)].name)));
        return;
    }
    const int next = current_ + 1;
    if (next >= fileCount()) {
        rehearsal_ = false;
        stopMessage_ = QStringLiteral("Trabajo terminado.");
        refreshTime();
        popup::info(this, QStringLiteral("Trabajo terminado"),
                    QStringLiteral("Se ejecutaron los %1 archivos del trabajo. Apague el husillo, aspire el polvo y "
                                   "retire la placa con cuidado.")
                        .arg(fileCount()));
        return;
    }
    const auto &nf = files_[static_cast<size_t>(next)];
    // Máquina simulada: una herramienta nueva tiene otra longitud
    if (nf.toolChange)
        simLink_->simulateToolChange((next % 2) ? 1.37 : -0.84);
    ToolChangeDialog dlg(nf, machine_(), simLink_, this);
    bool go;
    if (popup::automaticAnswers())
        go = toolChangeHandler_ ? toolChangeHandler_(dlg) : dlg.tryContinue();
    else
        go = dlg.exec() == QDialog::Accepted;
    if (!go) {
        rehearsal_ = false;
        stopMessage_ = QStringLiteral("Trabajo detenido en el archivo %1 de %2.").arg(current_ + 1).arg(fileCount());
        refreshTime();
        return;
    }
    selectFile(next);
    rehearsal_ = true;   // selectFile no interrumpe el ensayo
    if (!confirmStart(next)) {
        rehearsal_ = false;
        return;
    }
    play();
}

void SimulationPage::openFile()
{
    QSettings s;
    const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir G-code"),
                                                   s.value(QStringLiteral("rutas/gcode")).toString(),
                                                   QStringLiteral("G-code (*.nc *.gcode *.ngc *.tap *.cnc *.txt);;Todos (*)"));
    if (f.isEmpty())
        return;
    s.setValue(QStringLiteral("rutas/gcode"), QFileInfo(f).absolutePath());
    QFile file(f);
    if (!file.open(QIODevice::ReadOnly)) {
        diag_->setText(QStringLiteral("<span style='color:#c0392b'>No se pudo abrir %1</span>").arg(f.toHtmlEscaped()));
        return;
    }
    loadText(QFileInfo(f).fileName(), file.readAll().toStdString());
}

void SimulationPage::selectFile(int index)
{
    pause();
    t_ = 0;
    nextEvent_ = 0;
    stopMessage_.clear();
    currentLine_ = -1;
    const Stock st = stock_();
    current_ = index >= 0 && index < static_cast<int>(files_.size()) ? index : -1;
    refreshFileList();
    if (current_ < 0) {
        prog_.reset();
        pushJobToView();
        code_->clear();
        info_->setText(QStringLiteral("<span style='color:gray'>Genere las trayectorias en <b>Operaciones</b> y pulse "
                                      "<b>Simular</b>, o abra un archivo de G-code.<br>La simulación es geométrica: "
                                      "no demuestra que el material se haya retirado realmente.</span>"));
        diag_->clear();
        refreshTime();
        return;
    }
    fileCombo_->setCurrentIndex(index);
    const auto &file = files_[static_cast<size_t>(index)];
    const QString name = QString::fromStdString(file.name);
    prog_ = static_cast<size_t>(index) < progs_.size() ? progs_[static_cast<size_t>(index)]
                                                        : std::make_shared<gcode::Program>(gcode::parseProgram(file.text, limitsOf(machine_())));
    pushJobToView();
    code_->setPlainText(QString::fromStdString(file.text));

    const auto &p = *prog_;
    info_->setText(QStringLiteral("<b>%1</b> (archivo %10 de %11)<br>%2 líneas · %3 movimientos%4<br>"
                                  "Tiempo estimado: <b>%5</b> (planificador con aceleraciones)<br>"
                                  "Corte %6 mm · rápidos %7 mm · Z de %8 a %9 mm")
                       .arg(name.toHtmlEscaped())
                       .arg(p.lineCount)
                       .arg(p.moves.size())
                       .arg(p.pauseCount ? QStringLiteral(" · <b>%1 M0</b>").arg(p.pauseCount) : QString())
                       .arg(QString::fromStdString(gcode::formatDuration(p.totalSeconds)))
                       .arg(p.cutLength, 0, 'f', 0)
                       .arg(p.rapidLength, 0, 'f', 0)
                       .arg(p.minZ, 0, 'f', 3)
                       .arg(p.maxZ, 0, 'f', 3)
                       .arg(index + 1)
                       .arg(fileCount()));
    QStringList rows;
    int shown = 0;
    for (const auto &d : p.diagnostics) {
        if (d.severity == Severity::Info || ++shown > 30)
            continue;
        const QString c = d.severity == Severity::Error ? "#c0392b" : "#b9770e";
        rows << QStringLiteral("<span style='color:%1'>%2%3</span>")
                    .arg(c, d.line ? QStringLiteral("Línea %1: ").arg(d.line) : QString(),
                         QString::fromStdString(d.message).toHtmlEscaped());
    }
    diag_->setText(rows.isEmpty() ? QStringLiteral("<span style='color:#1e8449'>Sin errores para GRBL 1.1.</span>")
                                  : rows.join(QStringLiteral("<br>")));
    refreshTime();
}

void SimulationPage::play()
{
    if (!prog_ || prog_->moves.empty())
        return;
    if (t_ >= totalTime() - 1e-9)
        seek(0);
    stopMessage_.clear();
    clock_.restart();
    timer_.start();
    view_->setInteractive(true);
    btnPlay_->setText(QStringLiteral("Pausa"));
    btnPlay_->setIcon(icons::icon(QStringLiteral("pause"), Qt::white));
    refreshTime();
}

void SimulationPage::pause()
{
    timer_.stop();
    view_->setInteractive(false);
    btnPlay_->setText(QStringLiteral("Reproducir"));
    btnPlay_->setIcon(icons::icon(QStringLiteral("play"), Qt::white));    refreshTime();   // los textos quedan con la posición exacta
}

void SimulationPage::seek(double s)
{
    t_ = std::clamp(s, 0.0, totalTime());
    // La siguiente pausa a detenerse es la primera posterior a t
    nextEvent_ = 0;
    if (prog_)
        for (const auto &e : prog_->events)
            if (e.kind == gcode::EventKind::Pause && e.time <= t_ + 1e-9)
                ++nextEvent_;
    refreshTime();
}

void SimulationPage::tick()
{
    if (!prog_) {
        pause();
        return;
    }
    const double dt = clock_.restart() / 1000.0 * speed_->currentData().toDouble();
    double next = t_ + dt;
    // ¿Hay una pausa del programa antes de `next`?
    size_t k = 0;
    for (const auto &e : prog_->events) {
        if (e.kind != gcode::EventKind::Pause)
            continue;
        if (k++ < nextEvent_)
            continue;
        if (e.time <= next) {
            t_ = e.time;
            ++nextEvent_;
            pause();
            stopMessage_ = QStringLiteral("<b>Pausa del programa</b> (línea %1): pulse Reproducir para continuar.").arg(e.line);
            refreshTime();
            popup::info(this, QStringLiteral("Pausa del programa (M0)"),
                        QStringLiteral("Línea %1: %2\n\nPulse Reproducir para continuar, como «Iniciar ciclo» en la máquina.")
                            .arg(e.line)
                            .arg(QString::fromStdString(e.text)));
            return;
        }
        break;
    }
    t_ = next;
    if (t_ >= totalTime()) {
        t_ = totalTime();
        pause();
        stopMessage_ = QStringLiteral("Fin del archivo.");
        refreshTime();
        onFileFinished();
        return;
    }
    refreshTime();
}

void SimulationPage::highlightLine(int line)
{
    if (line == currentLine_ || line <= 0)
        return;
    currentLine_ = line;
    QTextBlock b = code_->document()->findBlockByNumber(line - 1);
    if (!b.isValid())
        return;
    QTextCursor c(b);
    QTextEdit::ExtraSelection sel;
    sel.cursor = c;
    sel.cursor.clearSelection();
    const bool dark = theme::current() == theme::Mode::Dark;
    sel.format.setBackground(dark ? QColor(92, 76, 22) : QColor(255, 235, 150));
    sel.format.setForeground(dark ? QColor(255, 255, 255) : QColor(20, 24, 32));
    sel.format.setProperty(QTextFormat::FullWidthSelection, true);
    code_->setExtraSelections({sel});
    code_->setTextCursor(c);
    code_->centerCursor();
}

void SimulationPage::refreshTime()
{
    const double total = totalTime();
    view_->setTime(t_);
    timeline_->setPosition(current_, t_);
    // Durante la reproducción los textos y la línea resaltada del G-code se refrescan
    // unas 10 veces por segundo; la vista y la línea de tiempo, en cada fotograma.
    if (isPlaying() && textClock_.isValid() && textClock_.elapsed() < 100)
        return;
    textClock_.start();
    slider_->blockSignals(true);
    slider_->setValue(total > 0 ? static_cast<int>(std::lround(t_ / total * kSliderSteps)) : 0);
    slider_->blockSignals(false);
    timeLabel_->setText(QStringLiteral("%1 / %2").arg(hms(t_), hms(total)));
    if (!prog_ || prog_->moves.empty()) {
        status_->setText(stopMessage_);
        for (auto *l : lineInfo_)
            l->setText(QStringLiteral("—"));
        return;
    }
    size_t idx = 0;
    const cam::Point3 pos = prog_->positionAt(t_, &idx);
    idx = std::min(idx, prog_->moves.size() - 1);
    const auto &m = prog_->moves[idx];
    highlightLine(m.line);
    const QString kind = m.kind == gcode::MoveKind::Rapid ? QStringLiteral("rápido") : QStringLiteral("avance F%1").arg(m.feed, 0, 'f', 0);
    const QString spindle = m.spindleDir == 0 ? QStringLiteral("husillo parado")
                            : m.spindleDir == 4 ? QStringLiteral("láser S%1").arg(m.spindle, 0, 'f', 0)
                                                : QStringLiteral("husillo S%1").arg(m.spindle, 0, 'f', 0);
    QString txt = QStringLiteral("Línea %1 · %2 · %3 · X %4 Y %5 Z %6")
                      .arg(m.line)
                      .arg(kind, spindle)
                      .arg(pos.x, 0, 'f', 3)
                      .arg(pos.y, 0, 'f', 3)
                      .arg(pos.z, 0, 'f', 3);
    if (!stopMessage_.isEmpty())
        txt = stopMessage_ + QStringLiteral(" · ") + txt;
    status_->setText(txt);
    // Datos de la línea en curso (ventana del G-code)
    if (lineInfo_.size() == 8) {
        lineInfo_[0]->setText(QString::number(m.line));
        lineInfo_[1]->setText(m.kind == gcode::MoveKind::Rapid ? QStringLiteral("Rápido (G0)") : QStringLiteral("Corte"));
        lineInfo_[2]->setText(QStringLiteral("%1").arg(pos.x, 0, 'f', 3));
        lineInfo_[3]->setText(QStringLiteral("%1").arg(pos.y, 0, 'f', 3));
        lineInfo_[4]->setText(QStringLiteral("%1").arg(pos.z, 0, 'f', 3));
        lineInfo_[5]->setText(m.kind == gcode::MoveKind::Rapid ? QStringLiteral("máx.")
                                                                : QStringLiteral("%1 mm/min").arg(m.feed, 0, 'f', 0));
        lineInfo_[6]->setText(m.spindleDir == 0   ? QStringLiteral("parado")
                              : m.spindleDir == 4 ? QStringLiteral("láser S%1").arg(m.spindle, 0, 'f', 0)
                                                  : QStringLiteral("%1 RPM").arg(m.spindle, 0, 'f', 0));
        const bool hasFile = current_ >= 0 && current_ < static_cast<int>(files_.size());
        lineInfo_[7]->setText(hasFile && !files_[current_].firstTool.empty()
                                  ? QString::fromStdString(files_[current_].firstTool)
                                  : QStringLiteral("—"));
    }
}

} // namespace adza::app
