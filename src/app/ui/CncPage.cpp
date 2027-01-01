// SPDX-License-Identifier: MIT
#include "CncPage.h"

#include "CalibrationPage.h"
#include "Controls.h"
#include "SendJobDialog.h"
#include "Theme.h"
#include "Icons.h"
#include "GrblSettingsDialog.h"
#include "JogKeysDialog.h"
#include "FlipDialog.h"
#include "services/JogController.h"
#include "services/GrblLink.h"
#include "grbl/GrblProtocol.h"
#include "SafetyDialogs.h"
#include "SimulationView.h"
#include "ToolChangeDialog.h"
#include "machine/GrblCommands.h"
#include "services/GcodeExport.h"
#include "calib/GcodeCorrector.h"
#include "services/JobSender.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QApplication>
#include <QDateTime>
#include <QAbstractSpinBox>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QSettings>
#include <QButtonGroup>
#include <QToolButton>
#include <QCheckBox>
#include <QFrame>
#include <QProgressBar>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSplitter>
#include <QStyle>
#include <QTabWidget>
#include <QTableView>
#include <QVBoxLayout>
#include <QGridLayout>
#include <QFrame>

#include <set>

namespace adza::app {

using board::MachiningSide;

namespace {
QString num(double v, int dec = 3)
{
    return QLocale().toString(v, 'f', dec);
}
QLabel *label(const QString &html)
{
    auto *l = new QLabel(html);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    return l;
}
const char *sideName(MachiningSide s) { return s == MachiningSide::Top ? "superior" : "inferior"; }

} // namespace

// ===========================================================================
SenderTableModel::SenderTableModel(JobSender *s, QObject *parent) : QAbstractTableModel(parent), s_(s)
{
    connect(s_, &JobSender::rowsReset, this, [this] {
        beginResetModel();
        endResetModel();
    });
    connect(s_, &JobSender::rowChanged, this, [this](int r) { emit dataChanged(index(r, 0), index(r, 3)); });
}

int SenderTableModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : static_cast<int>(s_->rows().size());
}

QVariant SenderTableModel::data(const QModelIndex &i, int role) const
{
    if (!i.isValid() || i.row() >= static_cast<int>(s_->rows().size()))
        return {};
    const SenderRow &r = s_->rows()[static_cast<size_t>(i.row())];
    if (role == Qt::DisplayRole) {
        switch (i.column()) {
        case 0: return r.line;
        case 1: return r.text;
        case 2:
            switch (r.state) {
            case SenderRow::Pending: return QStringLiteral("En cola");
            case SenderRow::Sent: return QStringLiteral("Enviada");
            case SenderRow::Done: return QStringLiteral("Hecha");
            case SenderRow::Error: return QStringLiteral("Error");
            }
            break;
        case 3: return r.reply;
        }
    }
    const bool dark = theme::current() == theme::Mode::Dark;
    if (role == Qt::BackgroundRole) {
        switch (r.state) {
        case SenderRow::Pending: return {};
        case SenderRow::Sent: return dark ? QColor(74, 62, 24) : QColor(255, 244, 200);
        case SenderRow::Done: return dark ? QColor(24, 58, 42) : QColor(222, 242, 226);
        case SenderRow::Error: return dark ? QColor(86, 30, 30) : QColor(250, 210, 205);
        }
    }
    if (role == Qt::ForegroundRole && r.state != SenderRow::Pending)
        return dark ? QColor(235, 238, 244) : QColor(30, 30, 30);
    return {};
}

QVariant SenderTableModel::headerData(int section, Qt::Orientation o, int role) const
{
    if (o != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    static const char *h[] = {"Línea", "Orden", "Estado", "Respuesta"};
    return QString::fromUtf8(h[section]);
}

// ===========================================================================
CncPage::CncPage(ProjectModel *model, MachineFn machine, QWidget *parent)
    : QWidget(parent), model_(model), machineFn_(std::move(machine))
{
    simLink_ = new SimulatedMachineLink(this);
    link_ = simLink_;
    jog_ = new JogController(this);
    jog_->setLink(link_);
    keys_ = JogKeys::load();
    connect(jog_, &JogController::interrupted, this, [this](const QString &why) {
        pressed_.clear();
        appendConsole(QStringLiteral("** Movimiento con el teclado detenido: %1").arg(why));
    });
    sender_ = new JobSender(this);
    sender_->setLink(link_);
    calib_ = new CalibrationPage(model_, machineFn_, link_);

    // Como en A1: el visualizador ocupa la página; máquinas y control flotan sobre él y abajo
    // van programa, consola, calibración y correcciones en pestañas
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    rootLayout_ = root;
    auto *leftSplit = new QSplitter(Qt::Vertical);
    mainSplit_ = leftSplit;
    root->addWidget(leftSplit);
    QWidget *machinesContent = buildMachines();
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        view_ = new SimulationView;
        view_->setMinimumSize(240, 140);
        view_->setObjectName(QStringLiteral("visualizadorCnc"));
        view_->setLive(true);
        view_->setSimpleStock(true);   // solo el prisma translúcido del material: vista ligera
        view_->setShowPaths(true);
        view_->setOverlay([this](QPainter &p, const SimulationView::MapFn &map, double ppm, bool threeD) {
            calib_->paintOverlay(p, map, ppm, threeD);
        });
        v->addWidget(view_, 1);
        // Barra vertical de vista sobre el visualizador (la misma que en Simular)
        auto *vbar = new QFrame(w);
        vbar->setObjectName(QStringLiteral("pildoraVisor"));
        auto *vl = new QVBoxLayout(vbar);
        vl->setContentsMargins(4, 6, 4, 6);
        vl->setSpacing(2);
        auto overlayBtn = [](const QString &icon, const QString &tip, const QString &name) {
            auto *b = new QToolButton;
            b->setIcon(icons::icon(icon));
            b->setIconSize(QSize(18, 18));
            b->setToolTip(tip);
            b->setObjectName(name);
            return b;
        };
        planBtn_ = overlayBtn(QStringLiteral("grid"), QStringLiteral("Vista en planta"), QStringLiteral("vistaPlantaCnc"));
        threeDBtn_ = overlayBtn(QStringLiteral("cube"), QStringLiteral("Vista 3D"), QStringLiteral("vista3DCnc"));
        follow_ = overlayBtn(QStringLiteral("follow"), QStringLiteral("Seguir la herramienta"), QStringLiteral("seguirHerramientaCnc"));
        zoomTool_ = overlayBtn(QStringLiteral("target"), QStringLiteral("Ampliar en la herramienta: planta de 12 mm centrada en ella, para alinear a ojo"),
                               QStringLiteral("ampliarHerramienta"));
        auto *fit = overlayBtn(QStringLiteral("fit"), QStringLiteral("Ajustar a la vista"), QStringLiteral("ajustarVistaCnc"));
        for (auto *b : {planBtn_, threeDBtn_, follow_, zoomTool_})
            b->setCheckable(true);
        auto *viewGroup = new QButtonGroup(this);
        viewGroup->addButton(planBtn_);
        viewGroup->addButton(threeDBtn_);
        planBtn_->setChecked(true);
        for (QToolButton *b : {planBtn_, threeDBtn_, follow_, zoomTool_, fit})
            vl->addWidget(b);
        vbar->adjustSize();
        vbar->move(12, 12);
        vbar->raise();
        view_->setViewCubeOrigin(QPointF(12 + vbar->width() + 10, 8));
        leftSplit->addWidget(w);
        viewHost_ = w;
        connect(planBtn_, &QToolButton::toggled, this, [this](bool on) {
            if (on)
                view_->setMode(SimulationView::Mode::Plan);
        });
        connect(threeDBtn_, &QToolButton::toggled, this, [this](bool on) {
            if (!on)
                return;
            if (zoomTool_->isChecked())
                zoomTool_->setChecked(false);   // la ampliación es en planta
            view_->setMode(SimulationView::Mode::ThreeD);
        });
        connect(follow_, &QToolButton::toggled, this, [this](bool on) {
            view_->setCameraMode(on ? SimulationView::CameraMode::FollowTool : SimulationView::CameraMode::Standard);
        });
        connect(zoomTool_, &QToolButton::toggled, this, [this](bool on) {
            if (on && !planBtn_->isChecked())
                planBtn_->setChecked(true);
            view_->setToolZoom(on ? std::max(20.0, view_->height() / 12.0) : 0.0);
        });
        connect(fit, &QToolButton::clicked, view_, &SimulationView::fit);
    }
    {
        auto *g = new QGroupBox(QStringLiteral("Programa"));
        auto *v = new QVBoxLayout(g);
        auto *top = new QHBoxLayout;
        programInfo_ = new QLabel(QStringLiteral("Sin programa cargado."));
        fileCombo_ = new QComboBox;
        fileCombo_->setObjectName(QStringLiteral("archivoCnc"));
        fileCombo_->setMinimumWidth(160);
        top->addWidget(programInfo_, 1);
        top->addWidget(fileCombo_);
        v->addLayout(top);
        table_ = new SenderTableModel(sender_, this);
        program_ = new QTableView;
        program_->setMinimumHeight(70);
        program_->setObjectName(QStringLiteral("programaCnc"));
        program_->setModel(table_);
        program_->verticalHeader()->setVisible(false);
        program_->verticalHeader()->setDefaultSectionSize(20);
        // Anchos fijos: «ajustar al contenido» mide las miles de filas en cada cambio de estado
        // de una línea (con un programa grande, el envío se volvía lentísimo)
        program_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
        program_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        program_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Fixed);
        program_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
        program_->setColumnWidth(0, 64);
        program_->setColumnWidth(2, 96);
        program_->verticalHeader()->setSectionResizeMode(QHeaderView::Fixed);
        program_->setSelectionBehavior(QAbstractItemView::SelectRows);
        program_->setEditTriggers(QAbstractItemView::NoEditTriggers);
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPointSizeF(9);
        program_->setFont(mono);
        v->addWidget(program_, 1);
        auto *row = new QHBoxLayout;
        auto *bLoad = new QPushButton(icons::icon(QStringLiteral("load")), QStringLiteral("Cargar trabajo"));
        bLoad->setToolTip(QStringLiteral("Cargar el trabajo del proyecto (con las correcciones activas)"));
        bLoad->setObjectName(QStringLiteral("cargarTrabajo"));
        auto *bOpen = new QPushButton(icons::icon(QStringLiteral("folder")), QStringLiteral("Abrir…"));
        bOpen->setToolTip(QStringLiteral("Abrir un archivo de G-code"));
        btnSend_ = new QPushButton(icons::icon(QStringLiteral("send"), Qt::white), QStringLiteral("Enviar…"));
        btnSend_->setObjectName(QStringLiteral("enviarPrograma"));
        btnSend_->setToolTip(QStringLiteral("Abre el diálogo «Enviar a la CNC»: correcciones, avisos y comprobaciones."));
        theme::setRole(btnSend_, theme::Role::Primary);
        btnPause_ = new QPushButton(icons::icon(QStringLiteral("pause")), QStringLiteral("Pausa"));
        btnStop_ = new QPushButton(icons::icon(QStringLiteral("stop"), QColor(192, 57, 43)), QStringLiteral("Detener"));
        theme::setRole(btnStop_, theme::Role::Danger);
        speed_ = new QComboBox;
        speed_->setObjectName(QStringLiteral("velocidadEnvio"));
        for (int f : {1, 5, 20, 100, 1000})
            speed_->addItem(QStringLiteral("×%1").arg(f), f);
        speed_->setCurrentIndex(1);
        speed_->setToolTip(QStringLiteral("Velocidad del ensayo con la máquina simulada: el envío del programa y también "
                                          "los movimientos de la calibración, el Z-probe y los sondeos"));
        theme::markExpert(bOpen);
        // Dos filas (en una sola no cabía en una pantalla de portátil)
        row->addWidget(btnSend_);
        row->addWidget(btnPause_);
        row->addWidget(btnStop_);
        row->addStretch();
        auto *row2 = new QHBoxLayout;
        row2->addWidget(bLoad);
        row2->addWidget(bOpen);
        row2->addStretch();
        row2->addWidget(new QLabel(QStringLiteral("Simulación:")));
        row2->addWidget(speed_);
        // Los botones del envío y el progreso van en la ventana CONTROL (como en A1)
        jobBox_ = new QGroupBox(QStringLiteral("Trabajo"));
        jobBox_->setObjectName(QStringLiteral("grupoTrabajo"));
        auto *jv = new QVBoxLayout(jobBox_);
        jv->addLayout(row2);
        jv->addLayout(row);
        bar_ = new QProgressBar;
        bar_->setObjectName(QStringLiteral("barraProgreso"));
        bar_->setRange(0, 1000);
        bar_->setValue(0);
        bar_->setTextVisible(false);
        auto *prow = new QHBoxLayout;
        progress_ = new QLabel;
        progress_->setObjectName(QStringLiteral("progresoEnvio"));
        remaining_ = new QLabel;
        remaining_->setObjectName(QStringLiteral("tiempoRestante"));
        remaining_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
        prow->addWidget(progress_, 1);
        prow->addWidget(remaining_);
        jv->addWidget(bar_);
        jv->addLayout(prow);
        programBox_ = g;
        connect(bLoad, &QPushButton::clicked, this, &CncPage::loadProjectJob);
        connect(bOpen, &QPushButton::clicked, this, [this] {
            QSettings s;
            const QString f = QFileDialog::getOpenFileName(this, QStringLiteral("Abrir G-code"),
                                                           s.value(QStringLiteral("rutas/gcode")).toString(),
                                                           QStringLiteral("G-code (*.nc *.gcode *.ngc *.tap *.cnc *.txt);;Todos (*)"));
            if (f.isEmpty())
                return;
            s.setValue(QStringLiteral("rutas/gcode"), QFileInfo(f).absolutePath());
            QFile file(f);
            if (!file.open(QIODevice::ReadOnly)) {
                popup::warning(this, QStringLiteral("Abrir G-code"), file.errorString());
                return;
            }
            cam::GcodeFile gf;
            gf.name = QFileInfo(f).fileName().toStdString();
            gf.title = gf.name;
            gf.text = file.readAll().toStdString();
            projectJob_ = false;
            loadFiles({gf}, QFileInfo(f).fileName());
        });
        connect(btnSend_, &QPushButton::clicked, this, &CncPage::openSendDialog);
        connect(btnPause_, &QPushButton::clicked, this, &CncPage::pauseOrResume);
        connect(btnStop_, &QPushButton::clicked, this, &CncPage::stopJob);
        connect(speed_, &QComboBox::currentIndexChanged, this, [this] {
        sender_->setSpeed(speed_->currentData().toDouble());
        simLink_->setTimeFactor(speed_->currentData().toDouble());   // también calibración y sondeos
    });
        connect(fileCombo_, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (updating_ || i < 0)
                return;
            sender_->showFile(i);
            pushJobToView();
        });
    }

    // --- Derecha: estado, control y pestañas -----------------------------------
    auto *rightW = new QWidget;
    auto *right = new QVBoxLayout(rightW);
    right->setContentsMargins(0, 0, 0, 0);
    {
        auto *g = new QGroupBox(QStringLiteral("Estado"));
        auto *v = new QVBoxLayout(g);
        v->setSpacing(4);
        state_ = new QLabel;
        state_->setObjectName(QStringLiteral("estadoCnc"));
        state_->setTextFormat(Qt::RichText);
        v->addWidget(state_);
        // Coordenadas de trabajo: compactas, del tamaño del resto del texto
        auto *tiles = new QHBoxLayout;
        tiles->setSpacing(6);
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setBold(true);
        const char *axes[] = {"X", "Y", "Z"};
        for (int i = 0; i < 3; ++i) {
            auto *f = new QFrame;
            f->setObjectName(QStringLiteral("tarjetaEje"));
            auto *fh = new QHBoxLayout(f);
            fh->setContentsMargins(8, 2, 8, 2);
            fh->setSpacing(6);
            auto *cap = new QLabel(QString::fromLatin1(axes[i]));
            cap->setObjectName(QStringLiteral("tituloTarjeta"));
            cap->setToolTip(QStringLiteral("Coordenada de trabajo"));
            tile_[i] = new QLabel(QStringLiteral("0,000"));
            tile_[i]->setFont(mono);
            tile_[i]->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
            fh->addWidget(cap);
            fh->addWidget(tile_[i], 1);
            tiles->addWidget(f, 1);
        }
        v->addLayout(tiles);
        work_ = new QLabel;
        work_->setVisible(false);   // texto completo (pruebas y lectores de pantalla)
        v->addWidget(work_);
        machinePos_ = new QLabel(this);   // coordenadas de máquina y origen G54: en la ayuda de la posición
        machinePos_->hide();
        // Retener / reanudar / reiniciar (solo con la máquina conectada)
        realtimeBox_ = new QWidget;
        realtimeBox_->setObjectName(QStringLiteral("tiempoReal"));
        auto *rt = new QVBoxLayout(realtimeBox_);
        rt->setContentsMargins(0, 2, 0, 0);
        rt->setSpacing(2);
        auto *r1 = new QHBoxLayout;
        r1->setSpacing(4);
        auto rtButton = [this](const QString &icon, const QString &text, const QString &name, const QString &tip, auto fn) {
            auto *b = new QPushButton(icons::icon(icon), text);
            b->setObjectName(name);
            b->setToolTip(tip);
            b->setProperty("compacto", true);
            connect(b, &QPushButton::clicked, this, fn);
            return b;
        };
        r1->addWidget(rtButton(QStringLiteral("pause"), QStringLiteral("Retener"), QStringLiteral("retenerAvance"),
                               QStringLiteral("Retención de avance (!): la máquina frena y se detiene sin perder la posición"),
                               [this] {
                                   if (sender_->state() == JobSender::State::Running)
                                       sender_->pause();
                                   else if (link_)
                                       link_->realtime('!');
                               }));
        r1->addWidget(rtButton(QStringLiteral("play"), QStringLiteral("Reanudar"), QStringLiteral("reanudarCiclo"),
                               QStringLiteral("Reanudar (~) tras una retención"), [this] {
                                   if (sender_->state() == JobSender::State::Paused)
                                       sender_->resume();
                                   else if (link_)
                                       link_->realtime('~');
                               }));
        auto *reset = rtButton(QStringLiteral("stop"), QStringLiteral("Reiniciar"), QStringLiteral("reiniciarGrbl"),
                               QStringLiteral("Reinicio de GRBL (Ctrl-X). Si la máquina se mueve, primero frena."),
                               [this] {
                                   if (sender_->busy())
                                       stopJob();
                                   else if (link_)
                                       link_->stopMotion();
                               });
        reset->setIcon(icons::icon(QStringLiteral("stop"), QColor(192, 57, 43)));
        r1->addWidget(reset);
        r1->addStretch();
        rt->addLayout(r1);
        ovLabel_ = new QLabel;
        ovLabel_->setObjectName(QStringLiteral("ajustesEnMarcha"));
        ovLabel_->setTextFormat(Qt::RichText);
        rt->addWidget(ovLabel_);
        realtimeBox_->setVisible(false);
        v->addWidget(realtimeBox_);
        // Avance de los movimientos manuales y husillo
        auto *man = new QGridLayout;
        man->setHorizontalSpacing(6);
        man->setVerticalSpacing(3);
        manualFeed_ = new QSpinBox;
        manualFeed_->setObjectName(QStringLiteral("avanceManual"));
        manualFeed_->setRange(10, 20000);
        manualFeed_->setSingleStep(100);
        manualFeed_->setSuffix(QStringLiteral(" mm/min"));
        manualFeed_->setValue(1000);
        manualFeed_->setToolTip(QStringLiteral("Avance de los movimientos manuales (botones de Mover y teclado). "
                                               "No cambia el del programa. Z se mueve como mucho a su máximo."));
        spindleRpm_ = new QSpinBox;
        spindleRpm_->setObjectName(QStringLiteral("rpmHusillo"));
        spindleRpm_->setSuffix(QStringLiteral(" RPM"));
        spindleRpm_->setSingleStep(500);
        spindleRpm_->setToolTip(QStringLiteral("Velocidad del husillo al encenderlo a mano (como mucho, la máxima de la máquina)"));
        spindleBtn_ = new QPushButton(icons::icon(QStringLiteral("bolt")), QStringLiteral("Encender"));
        spindleBtn_->setObjectName(QStringLiteral("encenderHusillo"));
        spindleBtn_->setCheckable(true);
        spindleBtn_->setProperty("compacto", true);
        spindleBtn_->setToolTip(QStringLiteral("Encender (M3) o apagar (M5) el husillo"));
        man->addWidget(new QLabel(QStringLiteral("Avance manual:")), 0, 0);
        man->addWidget(manualFeed_, 0, 1);
        spindleLabel_ = new QLabel(QStringLiteral("Husillo:"));
        spindleLabel_->setObjectName(QStringLiteral("etiquetaHusillo"));
        man->addWidget(spindleLabel_, 1, 0);
        man->addWidget(spindleRpm_, 1, 1);
        man->addWidget(spindleBtn_, 1, 2);
        // Modo láser de GRBL ($32) y puntero (potencia mínima visible)
        laserModeBtn_ = new QPushButton(icons::icon(QStringLiteral("laser")), QStringLiteral("Modo láser"));
        laserModeBtn_->setObjectName(QStringLiteral("modoLaser"));
        laserModeBtn_->setCheckable(true);
        laserModeBtn_->setProperty("compacto", true);
        laserModeBtn_->setToolTip(QStringLiteral("Activar o desactivar el modo láser de GRBL ($32). En modo láser, el "
                                                 "encendido manual es la potencia del láser en %."));
        pointerBtn_ = new QPushButton(icons::icon(QStringLiteral("target")), QStringLiteral("Puntero"));
        pointerBtn_->setObjectName(QStringLiteral("punteroLaser"));
        pointerBtn_->setCheckable(true);
        pointerBtn_->setProperty("compacto", true);
        man->addWidget(laserModeBtn_, 2, 1);
        man->addWidget(pointerBtn_, 2, 2);
        man->setColumnStretch(1, 1);
        v->addLayout(man);
        connect(manualFeed_, &QSpinBox::valueChanged, this, [this](int f) { calib_->setManualFeed(f); });
        connect(spindleBtn_, &QPushButton::clicked, this, &CncPage::toggleSpindle);
        connect(laserModeBtn_, &QPushButton::clicked, this, [this](bool on) {
            if (!setLaserMode(on, true))
                refreshSpindleUi();
        });
        connect(pointerBtn_, &QPushButton::clicked, this, [this](bool on) {
            if (!setLaserPointer(on))
                refreshSpindleUi();
        });
        connect(spindleRpm_, &QSpinBox::valueChanged, this, [this](int v) {
            if (laserMode())
                laserPercent_ = v;
            else
                spindleValue_ = v;
        });
        refreshManualLimits();
        right->addWidget(g);
    }
    {
        auto *g = new QGroupBox(QStringLiteral("Mover"));
        auto *v = new QVBoxLayout(g);
        v->setSpacing(5);
        auto *pad = new JogPad(true);
        pad->setMaximumWidth(250);
        connect(pad, &JogPad::jog, this, [this](int dx, int dy) {
            if (sender_->busy())
                return;   // no se mueve a mano con un programa en curso
            const double st = stepValue();
            calib_->jog(dx * st, dy * st, 0);
        });
        connect(pad, &JogPad::home, this, [this] {
            if (!sender_->busy())
                calib_->goTo(0, 0);
        });
        connect(pad, &JogPad::machineHome, this, &CncPage::homeMachine);
        connect(pad, &JogPad::jogZ, this, [this](int dz) {
            if (!sender_->busy())
                calib_->jog(0, 0, dz * stepValue());
        });
        auto *h = new QHBoxLayout;
        h->addWidget(pad);
        // A la derecha: paso, teclado y desbloqueo
        auto *col = new QGridLayout;
        col->setHorizontalSpacing(6);
        col->setVerticalSpacing(5);
        step_ = new QComboBox;
        step_->setObjectName(QStringLiteral("pasoMover"));
        step_->setEditable(true);
        step_->setInsertPolicy(QComboBox::NoInsert);
        step_->setToolTip(QStringLiteral("Distancia de cada pulsación de los botones de Mover (mm). Puede escribir otra."));
        for (const char *t : {"0.01", "0.05", "0.1", "0.5", "1", "5", "10", "50"})
            step_->addItem(QLocale().toString(QString::fromLatin1(t).toDouble()), QString::fromLatin1(t).toDouble());
        step_->setCurrentIndex(step_->findData(1.0));
        auto *stepUnit = new QLabel(QStringLiteral("mm"));
        col->addWidget(new QLabel(QStringLiteral("Paso:")), 0, 0);
        col->addWidget(step_, 0, 1);
        col->addWidget(stepUnit, 0, 2);
        // Movimiento con el teclado: mantener pulsada = mover, soltar = parar (teclas: menú Máquina)
        keyboardBtn_ = new QPushButton(icons::icon(QStringLiteral("move")), QStringLiteral("Teclado"));
        keyboardBtn_->setObjectName(QStringLiteral("moverConTeclado"));
        keyboardBtn_->setCheckable(true);
        keyboardBtn_->setProperty("compacto", true);
        keyboardBtn_->setToolTip(QStringLiteral("Mover la máquina mientras se mantiene pulsada una tecla (se detiene al "
                                                "soltarla). Solo en esta pestaña y sin programa en curso.\n"
                                                "Las teclas se eligen en Máquina → Teclas de movimiento…"));
        col->addWidget(keyboardBtn_, 1, 0, 1, 3);
        auto *unlock = new QPushButton(QStringLiteral("Desbloquear ($X)"));
        unlock->setObjectName(QStringLiteral("desbloquearGrbl"));
        unlock->setProperty("compacto", true);
        unlock->setToolTip(QStringLiteral("Quita el bloqueo de alarma de GRBL ($X)"));
        connect(unlock, &QPushButton::clicked, this, [this] { sendConsole(QStringLiteral("$X")); });
        col->addWidget(unlock, 2, 0, 1, 3);
        col->setRowStretch(3, 1);
        h->addLayout(col, 1);
        v->addLayout(h);
        // Cero de trabajo en la posición actual (G10 L20 P1), en una fila
        auto *zr = new QHBoxLayout;
        zr->setSpacing(4);
        const struct {
            const char *text, *name, *tip;
            bool x, y, z;
        } zeros[] = {
            {"X0", "ceroX", "Cero de trabajo X aquí (G10 L20 P1 X0)", true, false, false},
            {"Y0", "ceroY", "Cero de trabajo Y aquí (G10 L20 P1 Y0)", false, true, false},
            {"XY0", "ceroXY", "Cero de trabajo X e Y aquí (G10 L20 P1 X0 Y0)", true, true, false},
            {"Z0", "ceroZ", "Cero de trabajo Z aquí, a mano (G10 L20 P1 Z0).\nPara medirlo con la sonda use «Z-probe».", false,
             false, true},
        };
        for (const auto &z : zeros) {
            auto *b = new QPushButton(QString::fromLatin1(z.text));
            b->setObjectName(QString::fromLatin1(z.name));
            b->setToolTip(QString::fromUtf8(z.tip));
            b->setProperty("compacto", true);
            b->setMinimumWidth(0);
            b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            const bool x = z.x, y = z.y, zz = z.z;
            connect(b, &QPushButton::clicked, this, [this, x, y, zz] { setWorkZero(x, y, zz); });
            zr->addWidget(b);
        }
        auto *probeZ = new QPushButton(QStringLiteral("Z-probe"));
        probeZ->setObjectName(QStringLiteral("ceroZSonda"));
        probeZ->setToolTip(QStringLiteral("Mide el cero Z con la sonda de continuidad (G38.2)"));
        probeZ->setProperty("compacto", true);
        probeZ->setMinimumWidth(0);
        probeZ->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        connect(probeZ, &QPushButton::clicked, this, [this] { calib_->zeroZWithContinuity(); });
        zr->addWidget(probeZ);
        v->addLayout(zr);
        keysInfo_ = new QLabel;
        keysInfo_->setObjectName(QStringLiteral("textoSecundario"));
        keysInfo_->setWordWrap(true);
        v->addWidget(keysInfo_);
        connect(keyboardBtn_, &QPushButton::toggled, this, [this](bool on) { setKeyboardJog(on); });
        right->addWidget(g);
    }
    auto *tabs = new QTabWidget;
    panelTabs_ = tabs;
    tabs->setObjectName(QStringLiteral("panelCnc"));
    tabs->setDocumentMode(true);
    programBox_->setTitle(QString());
    tabs->addTab(programBox_, QStringLiteral("Programa"));
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        console_ = new QPlainTextEdit;
        console_->setObjectName(QStringLiteral("consola"));
        console_->setReadOnly(true);
        console_->setMaximumBlockCount(3000);
        QFont mono(QStringLiteral("monospace"));
        mono.setStyleHint(QFont::Monospace);
        mono.setPointSizeF(9);
        console_->setFont(mono);
        v->addWidget(console_, 1);
        auto *row = new QHBoxLayout;
        consoleIn_ = new QLineEdit;
        consoleIn_->setObjectName(QStringLiteral("ordenConsola"));
        consoleIn_->setPlaceholderText(QStringLiteral("Orden para GRBL (p. ej. $$, ?, G0 X10, $X)"));
        auto *bSend = new QPushButton(icons::icon(QStringLiteral("send"), Qt::white), QString());
        bSend->setObjectName(QStringLiteral("enviarOrden"));
        bSend->setToolTip(QStringLiteral("Enviar la orden"));
        theme::setRole(bSend, theme::Role::Primary);
        auto *bClear = new QPushButton(icons::icon(QStringLiteral("trash")), QString());
        bClear->setToolTip(QStringLiteral("Limpiar la consola"));
        row->addWidget(consoleIn_, 1);
        row->addWidget(bSend);
        row->addWidget(bClear);
        v->addLayout(row);
        consoleProgram_ = new QCheckBox(QStringLiteral("Mostrar también las líneas del programa"));
        v->addWidget(consoleProgram_);
        auto submit = [this] {
            const QString t = consoleIn_->text().trimmed();
            if (t.isEmpty())
                return;
            sendConsole(t);
            consoleIn_->clear();
        };
        connect(consoleIn_, &QLineEdit::returnPressed, this, submit);
        connect(bSend, &QPushButton::clicked, this, submit);
        connect(bClear, &QPushButton::clicked, console_, &QPlainTextEdit::clear);
        tabs->addTab(w, QStringLiteral("Consola"));
    }
    {
        auto *scroll = new QScrollArea;
        // Sin comprimir los campos: si no cabe, se desplaza
        calib_->setMinimumHeight(std::max(680, calib_->sizeHint().height()));
        scroll->setWidget(calib_);
        scroll->setWidgetResizable(true);
        tabs->addTab(scroll, QStringLiteral("Calibración"));
    }
    tabs->addTab(new FitScrollArea(buildCorrections(), 80), QStringLiteral("Correcciones"));
    leftSplit->addWidget(tabs);
    // Como en A1, el panel de abajo empieza plegado (solo las pestañas): el visualizador
    // ocupa la página. Un clic en una pestaña lo abre; la flecha de la esquina lo pliega.
    panelToggle_ = new QToolButton;
    panelToggle_->setObjectName(QStringLiteral("plegarPanelCnc"));
    panelToggle_->setAutoRaise(true);
    panelToggle_->setIconSize(QSize(14, 14));
    tabs->setCornerWidget(panelToggle_, Qt::TopRightCorner);
    connect(panelToggle_, &QToolButton::clicked, this, [this] { setPanelCollapsed(!panelCollapsed_); });
    connect(tabs->tabBar(), &QTabBar::tabBarClicked, this, [this](int) {
        if (panelCollapsed_)
            setPanelCollapsed(false);
    });
    leftSplit->setStretchFactor(0, 3);
    leftSplit->setStretchFactor(1, 2);
    leftSplit->setCollapsible(0, false);
    leftSplit->setCollapsible(1, false);
    leftSplit->setSizes({640, 240});
    connect(leftSplit, &QSplitter::splitterMoved, this, [this] { userSplit_ = true; });
    setPanelCollapsed(true);
    // Ventanas flotantes sobre el visualizador: MÁQUINAS (izquierda) y CONTROL (derecha)
    machinesWindow_ = new FloatingPanel(QStringLiteral("Máquinas"), QStringLiteral("plug"), false, viewHost_);
    machinesWindow_->setObjectName(QStringLiteral("ventanaMaquinas"));
    machinesWindow_->setContent(machinesContent);
    machinesWindow_->resize(260, 330);
    machinesWindow_->placeAt(Qt::TopLeftCorner, 10);
    machinesWindow_->move(70, 10);   // a la derecha de la barra de vista
    machinesWindow_->hide();         // se abre con CONEXIÓN; el estado ya está en CONTROL
    controlWindow_ = new FloatingPanel(QStringLiteral("Control"), QStringLiteral("move"), false, this);
    controlWindow_->setObjectName(QStringLiteral("ventanaControl"));
    right->addWidget(jobBox_);
    right->addStretch();
    rightW->setObjectName(QStringLiteral("controlesCnc"));
    controlWindow_->setContent(rightW);
    controlWindow_->resize(std::max(400, rightW->sizeHint().width() + 34), 520);
    controlWindow_->setFillHeight(true);
    controlWindow_->placeAt(Qt::TopRightCorner, 8);
    controlWindow_->installEventFilter(this);
    rightSplit_ = nullptr;

    // --- Conexiones ------------------------------------------------------------
    {
        MachineLink *l = link_;
        link_ = nullptr;
        setActiveLink(l);   // conecta las señales de la máquina activa
    }
    connect(sender_, &JobSender::progress, this, &CncPage::updateLive);
    connect(sender_, &JobSender::stateChanged, this, &CncPage::updateState);
    connect(sender_, &JobSender::fileFinished, this, &CncPage::onFileFinished);
    connect(sender_, &JobSender::stopped, this, [this](const QString &why) {
        markSectionProgress(sender_->currentFile(), false);   // corte por secciones: lo confirmado
        appendConsole(QStringLiteral("** %1").arg(why));
        if (sender_->state() == JobSender::State::Error)
            popup::warning(this, QStringLiteral("Envío detenido"), why);
    });
    connect(calib_, &CalibrationPage::logText, this, &CncPage::appendConsole);
    connect(calib_, &CalibrationPage::overlayChanged, this, [this] {
        if (sender_->fileCount() == 0 && view_->defaultSide() != calib_->side())
            pushJobToView();
        view_->update();
    });
    connect(calib_, &CalibrationPage::editFiducialsRequested, this, &CncPage::editFiducialsRequested);
    connect(calib_, &CalibrationPage::cutSectionRequested, this, &CncPage::loadSectionJob);
    connect(calib_, &CalibrationPage::laserPointerRequested, this, [this](bool on) {
        if (on && !laserMode() && !setLaserMode(true, !laserAsked_))
            return;
        if (on)
            laserAsked_ = true;
        setLaserPointer(on);
    });
    connect(calib_, &CalibrationPage::drillFiducialsRequested, this, &CncPage::loadFiducialDrillJob);
    // Vista previa de los puntos de la calibración: clic izquierdo desactiva, derecho reactiva
    view_->setClickHandler([this](const QPointF &pos, Qt::MouseButton b) {
        if (b != Qt::LeftButton && b != Qt::RightButton)
            return false;
        return calib_->previewClick(
            pos, b == Qt::RightButton, [this](double x, double y, double z, QPointF &out) { return view_->toScreen(x, y, z, out); },
            [this](double x, double y, double z) { return view_->cameraDistance(x, y, z); });
    });
    // Si una medición falla, la vista se queda en el punto del fallo (marcado en naranja)
    connect(calib_, &CalibrationPage::failureAt, this, [this](double x, double y, double z) {
        if (zoomTool_->isChecked())
            zoomTool_->setChecked(false);
        view_->centerOn(x, y, z);
    });
    connect(calib_, &CalibrationPage::zoomToToolRequested, zoomTool_, &QToolButton::setChecked);
    connect(calib_, &CalibrationPage::reviewRequested, this, [this] { showPanelTab(QStringLiteral("Correcciones")); });
    connect(model_, &ProjectModel::boardChanged, this, &CncPage::pushJobToView);
    sender_->setSpeed(speed_->currentData().toDouble());
    // La máquina simulada se mueve en el tiempo al mismo ritmo que el ensayo del envío:
    // así se ven moverse el Z-probe, los bordes, el mapa de alturas y los fiduciales
    simLink_->setTimeFactor(speed_->currentData().toDouble());
    pushJobToView();
    updateState();
    updateLive();
    // Teclas de movimiento: se escuchan en toda la aplicación, pero solo actúan en esta pestaña
    qApp->installEventFilter(this);
    setKeyboardJog(QSettings().value(QStringLiteral("teclado/activo"), false).toBool());
}

// ---------------------------------------------------------------------------
// Envío
// ---------------------------------------------------------------------------
void CncPage::setPanelCollapsed(bool collapsed)
{
    panelCollapsed_ = collapsed;
    const int bar = panelTabs_->tabBar()->sizeHint().height() + 2;
    for (int i = 0; i < panelTabs_->count(); ++i)
        panelTabs_->widget(i)->setVisible(!collapsed && i == panelTabs_->currentIndex());
    panelTabs_->setMinimumHeight(collapsed ? bar : 150);
    panelTabs_->setMaximumHeight(collapsed ? bar : QWIDGETSIZE_MAX);
    panelToggle_->setIcon(icons::icon(collapsed ? QStringLiteral("up") : QStringLiteral("down")));
    panelToggle_->setToolTip(collapsed ? QStringLiteral("Abrir el panel") : QStringLiteral("Plegar el panel"));
    userSplit_ = false;
    const int H = mainSplit_->height();
    if (H > 0)
        mainSplit_->setSizes(collapsed ? QList<int>{H - bar, bar}
                                       : QList<int>{static_cast<int>(H * 0.7), std::max(150, H - static_cast<int>(H * 0.7))});
}

void CncPage::showPanelTab(const QString &title)
{
    setPanelCollapsed(false);
    for (int i = 0; i < panelTabs_->count(); ++i)
        if (panelTabs_->tabText(i).remove(QLatin1Char('&')) == title)
            panelTabs_->setCurrentIndex(i);
}

void CncPage::showControlWindow()
{
    controlWindow_->show();
    controlWindow_->raise();
}

void CncPage::showMachinesWindow()
{
    machinesWindow_->show();
    machinesWindow_->raise();
}

void CncPage::appendConsole(const QString &t)
{
    console_->appendPlainText(t);
    console_->verticalScrollBar()->setValue(console_->verticalScrollBar()->maximum());
}

QString CncPage::consoleText() const
{
    return console_->toPlainText();
}

void CncPage::sendConsole(const QString &line)
{
    if (sender_->busy() && line != QLatin1String("?") && !line.startsWith(QLatin1Char('$'))) {
        appendConsole(QStringLiteral("** El programa se está enviando: pause o detenga antes de mandar órdenes de movimiento."));
        return;
    }
    const QString up = line.trimmed().toUpper();
    if (up.startsWith(QLatin1String("$32=")) || up.startsWith(QLatin1String("$30="))) {
        // Cambio de modo a mano: se espera la respuesta y se adapta la interfaz
        QString reply;
        const bool ok = link_->sendSync(line, &reply);
        if (ok && up.startsWith(QLatin1String("$32=")) && (link_ != grbl_ || link_->isSimulated()))
            simLaserMode_ = up.mid(4).toDouble() > 0.5;
        if (ok && grbl_ && link_ == grbl_)
            grbl_->readSettings();
        refreshSpindleUi();
        return;
    }
    link_->send(line);   // la respuesta se escribe en la consola al llegar
}

bool CncPage::setWorkZero(bool x, bool y, bool z)
{
    if (sender_->busy()) {
        appendConsole(QStringLiteral("** El programa se está enviando: pause o detenga antes de cambiar el cero de trabajo."));
        return false;
    }
    return calib_->setAxesZeroHere(x, y, z);
}

QWidget *CncPage::buildMachines()
{
    auto *w = new QWidget;
    w->setObjectName(QStringLiteral("columnaMaquinas"));
    w->setAttribute(Qt::WA_StyledBackground, true);
    w->setMinimumWidth(240);
    w->setMaximumWidth(310);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(8);
    auto *title = new QLabel(QStringLiteral("MÁQUINAS"));
    title->setObjectName(QStringLiteral("tituloTarjeta"));
    title->hide();   // el título ya está en la ventana «Máquinas»
    v->addWidget(title);
    auto card = [v](const QString &obj) {
        auto *f = new QFrame;
        f->setObjectName(QStringLiteral("tarjetaMaquina"));
        f->setProperty("activa", false);
        f->setCursor(Qt::PointingHandCursor);
        auto *fl = new QHBoxLayout(f);
        fl->setContentsMargins(10, 8, 10, 8);
        auto *ic = new QLabel;
        ic->setPixmap(icons::pixmap(QStringLiteral("machine"), 22));
        auto *txt = new QLabel;
        txt->setObjectName(obj);
        txt->setTextFormat(Qt::RichText);
        txt->setWordWrap(true);
        fl->addWidget(ic, 0, Qt::AlignTop);
        fl->addWidget(txt, 1);
        v->addWidget(f);
        return f;
    };
    auto *sim = card(QStringLiteral("maquinaSimulada"));
    sim->setToolTip(QStringLiteral("Usar la máquina simulada (ensayo sin la CNC)"));
    auto *real = card(QStringLiteral("maquinaReal"));
    machineCards_ = {sim, real};
    sim->installEventFilter(this);

    // Puerto y conexión
    auto *portRow = new QHBoxLayout;
    portCombo_ = new QComboBox;
    portCombo_->setObjectName(QStringLiteral("puertoCnc"));
    portCombo_->setToolTip(QStringLiteral("Puerto serie de la CNC (los adaptadores CH340, FTDI o Arduino van primero)"));
    auto *refresh = new QPushButton(icons::icon(QStringLiteral("refresh")), QString());
    refresh->setToolTip(QStringLiteral("Volver a buscar puertos"));
    refresh->setFixedWidth(36);
    portRow->addWidget(portCombo_, 1);
    portRow->addWidget(refresh);
    v->addLayout(portRow);
    connectBtn_ = new QPushButton(icons::icon(QStringLiteral("plug"), Qt::white), QStringLiteral("Conectar"));
    connectBtn_->setObjectName(QStringLiteral("conectarMaquina"));
    theme::setRole(connectBtn_, theme::Role::Primary);
    v->addWidget(connectBtn_);
    connInfo_ = new QLabel;
    connInfo_->setObjectName(QStringLiteral("textoSecundario"));
    connInfo_->setWordWrap(true);
    connInfo_->setTextFormat(Qt::RichText);
    v->addWidget(connInfo_);
    settingsBtn_ = new QPushButton(icons::icon(QStringLiteral("cog")), QStringLiteral("Ajustes de GRBL ($$)…"));
    settingsBtn_->setObjectName(QStringLiteral("ajustesGrbl"));
    v->addWidget(settingsBtn_);
    connect(refresh, &QPushButton::clicked, this, &CncPage::refreshPorts);
    connect(connectBtn_, &QPushButton::clicked, this, [this] {
        if (grbl_ && grbl_->isConnected())
            disconnectMachine();
        else
            connectMachine(portCombo_->currentData().toString());
    });
    connect(settingsBtn_, &QPushButton::clicked, this, &CncPage::openGrblSettings);

    v->addSpacing(8);
    auto *ct = new QLabel(QStringLiteral("CORRECCIONES"));
    ct->setObjectName(QStringLiteral("tituloTarjeta"));
    v->addWidget(ct);
    correctionsMini_ = new QLabel;
    correctionsMini_->setObjectName(QStringLiteral("resumenCorrecciones"));
    correctionsMini_->setTextFormat(Qt::RichText);
    correctionsMini_->setWordWrap(true);
    v->addWidget(correctionsMini_);
    auto *review = new QPushButton(icons::icon(QStringLiteral("sliders")), QStringLiteral("Revisar"));
    connect(review, &QPushButton::clicked, this, [this] { showPanelTab(QStringLiteral("Correcciones")); });
    v->addWidget(review);
    v->addStretch(1);
    refreshPorts();
    return w;
}

bool CncPage::eventFilter(QObject *o, QEvent *e)
{
    // CONTROL ocupa todo el alto a la derecha: el visor y las pestañas le dejan su sitio
    if (o == controlWindow_ && controlWindow_ && rootLayout_
        && (e->type() == QEvent::Show || e->type() == QEvent::Hide || e->type() == QEvent::Resize)) {
        const bool docked = controlWindow_->isVisible() && !controlWindow_->isDetached();
        rootLayout_->setContentsMargins(0, 0, docked ? controlWindow_->width() + 16 : 0, 0);
        return false;
    }
    // Al perder el foco la ventana o la aplicación: se suelta todo (nunca queda moviéndose)
    if (jog_ && jog_->active()
        && (e->type() == QEvent::ApplicationDeactivate || e->type() == QEvent::WindowDeactivate
            || (e->type() == QEvent::ApplicationStateChange && QGuiApplication::applicationState() != Qt::ApplicationActive))) {
        releaseKeys();
    }
    if (keyboardJog_ && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
        if (handleJogKey(static_cast<QKeyEvent *>(e)))
            return true;
    }
    if (!machineCards_.isEmpty() && o == machineCards_.front() && e->type() == QEvent::MouseButtonRelease) {
        useSimulatedMachine();
        return true;
    }
    return QWidget::eventFilter(o, e);
}

bool CncPage::handleJogKey(QKeyEvent *ke)
{
    const int axis = keys_.axisOf(ke->key());
    if (ke->key() == Qt::Key_Shift && jog_->active()) {
        // Cambia de velocidad al pulsar o soltar Mayús con el movimiento en curso
        slow_ = ke->type() == QEvent::KeyPress;
        applyJog();
        return false;
    }
    if (axis < 0)
        return false;
    // Soltar una tecla que estaba moviendo la máquina vale siempre, esté donde esté el foco
    if (ke->type() == QEvent::KeyRelease && !ke->isAutoRepeat() && pressed_.contains(axis)) {
        pressed_.remove(axis);
        applyJog();
        return true;
    }
    // Solo en Dispositivo (o en una ventana suya que lo permita: cambio de herramienta,
    // volteo), con la ventana activa y sin escribir en un campo de texto
    QWidget *active = QApplication::activeWindow();
    const bool inDialog = active && active != window() && active->property("tecladoMovimiento").toBool();
    if (!inDialog && (!isVisible() || !window()->isActiveWindow()))
        return false;
    if (QWidget *f = QApplication::focusWidget()) {
        if (qobject_cast<QLineEdit *>(f) || qobject_cast<QAbstractSpinBox *>(f) || qobject_cast<QKeySequenceEdit *>(f)
            || (qobject_cast<QPlainTextEdit *>(f) && !static_cast<QPlainTextEdit *>(f)->isReadOnly())
            || (qobject_cast<QComboBox *>(f) && static_cast<QComboBox *>(f)->isEditable()))
            return false;
    }
    if (ke->isAutoRepeat())
        return true;   // la repetición del teclado no cuenta: se mueve mientras está pulsada
    if (ke->type() == QEvent::KeyPress) {
        if (sender_->busy())
            return true;
        pressed_.insert(axis);
        slow_ = ke->modifiers() & Qt::ShiftModifier;
    } else {
        pressed_.remove(axis);
    }
    applyJog();
    return true;
}

void CncPage::applyJog()
{
    QVector3D dir;
    for (int a : pressed_)
        dir += JogKeys::direction(a);
    if (dir.isNull()) {
        jog_->stop();
        return;
    }
    const double f = slow_ && keys_.shiftSlow ? 0.25 : 1.0;
    const auto m = machineFn_();
    const double feed = manualFeed_ ? manualFeed_->value() : keys_.feedXY;   // «Avance manual»
    jog_->move(dir, std::min(feed, m.maxFeedXY) * f, std::min(feed, m.maxFeedZ) * f);
}

void CncPage::releaseKeys()
{
    pressed_.clear();
    jog_->stop();
}

void CncPage::setKeyboardJog(bool on)
{
    if (!on)
        releaseKeys();
    keyboardJog_ = on;
    if (keyboardBtn_->isChecked() != on)
        keyboardBtn_->setChecked(on);
    QSettings().setValue(QStringLiteral("teclado/activo"), on);
    refreshKeysInfo();
}

void CncPage::setJogKeys(const JogKeys &k)
{
    releaseKeys();
    keys_ = k;
    keys_.save();
    refreshKeysInfo();
}

void CncPage::refreshKeysInfo()
{
    if (!keysInfo_)
        return;
    auto n = [this](int a) {
        switch (keys_.keys[a]) {
        case Qt::Key_Right: return QStringLiteral("→");
        case Qt::Key_Left: return QStringLiteral("←");
        case Qt::Key_Up: return QStringLiteral("↑");
        case Qt::Key_Down: return QStringLiteral("↓");
        case Qt::Key_PageUp: return QStringLiteral("RePág");
        case Qt::Key_PageDown: return QStringLiteral("AvPág");
        default: return JogKeysDialog::keyName(keys_.keys[a]);
        }
    };
    keysInfo_->setText(keyboardJog_ ? QStringLiteral("X %1 %2 · Y %3 %4 · Z %5 %6")
                                          .arg(n(JogKeys::XPlus), n(JogKeys::XMinus), n(JogKeys::YPlus), n(JogKeys::YMinus),
                                               n(JogKeys::ZPlus), n(JogKeys::ZMinus))
                                    : QString());
    keysInfo_->setVisible(keyboardJog_);   // las teclas solo se muestran mientras está activo
}

void CncPage::openJogKeysDialog()
{
    releaseKeys();
    const auto m = machineFn_();
    JogKeysDialog dlg(keys_, m.maxFeedXY, m.maxFeedZ, this);
    if (dlg.exec() == QDialog::Accepted)
        setJogKeys(dlg.keys());
}

void CncPage::resizeEvent(QResizeEvent *e)
{
    QWidget::resizeEvent(e);
    if (userSplit_ || !mainSplit_)
        return;
    // Mientras no se mueva el divisor: el visualizador, el 70 % del alto (o todo, plegado)
    const int H = mainSplit_->height();
    if (H > 0 && panelCollapsed_)
        mainSplit_->setSizes({H, 0});
    else if (H > 0)
        mainSplit_->setSizes({static_cast<int>(H * 0.7), std::max(150, H - static_cast<int>(H * 0.7))});
}

void CncPage::hideEvent(QHideEvent *e)
{
    releaseKeys();   // al cambiar de pestaña no sigue moviéndose
    QWidget::hideEvent(e);
}

void CncPage::refreshPorts()
{
    const QString current = portCombo_->currentData().toString();
    portCombo_->clear();
    for (const auto &p : availableSerialPorts())
        portCombo_->addItem(p.description.isEmpty() ? p.name : QStringLiteral("%1 — %2").arg(p.name, p.description), p.name);
    if (portCombo_->count() == 0)
        portCombo_->addItem(serialPortSupported() ? QStringLiteral("(no hay puertos serie)")
                                                  : QStringLiteral("(sin Qt Serial Port)"),
                            QString());
    portCombo_->addItem(QStringLiteral("Emulador GRBL (sin máquina)"), QString::fromLatin1(kEmulatorPort));
    const int i = portCombo_->findData(current);
    portCombo_->setCurrentIndex(i >= 0 ? i : 0);
}

bool CncPage::connectMachine(const QString &port)
{
    if (sender_->busy()) {
        popup::info(this, QStringLiteral("Conectar"), QStringLiteral("Hay un envío en curso: deténgalo antes de cambiar de máquina."));
        return false;
    }
    if (port.isEmpty()) {
        popup::warning(this, QStringLiteral("Conectar"),
                       serialPortSupported()
                           ? QStringLiteral("No hay ningún puerto serie. Conecte la CNC por USB, encienda la máquina y pulse "
                                            "el botón de actualizar puertos.")
                           : QStringLiteral("Este programa se compiló sin Qt Serial Port: instálelo con el Qt Maintenance "
                                            "Tool (Additional Libraries → Qt Serial Port) y vuelva a compilar. Mientras "
                                            "tanto puede ensayar con el «Emulador GRBL»."));
        return false;
    }
    if (grbl_) {
        // Un enlace por conexión: el anterior se descarta
        if (link_ == grbl_)
            setActiveLink(simLink_);
        grbl_->disconnectMachine();
        grbl_->deleteLater();
        grbl_ = nullptr;
    }
    const auto m = machineFn_();
    GrblTransport *t = nullptr;
    if (port == QLatin1String(kEmulatorPort)) {
        auto *e = new EmulatorTransport(m);
        e->setTimeScale(emulatorScale_);
        t = e;
    } else {
        t = new SerialTransport(port, m.baudRate);
    }
    grbl_ = new GrblMachineLink(t, this);
    connect(grbl_, &GrblMachineLink::connectionChanged, this, [this](bool on) {
        if (!on)
            appendConsole(QStringLiteral("** Desconectado de la máquina."));
        updateState();
    });
    connect(grbl_, &GrblMachineLink::alarmRaised, this, [this](int code, const QString &text) {
        appendConsole(QStringLiteral("** ALARMA %1: %2").arg(code).arg(text));
    });
    appendConsole(QStringLiteral("** Conectando con %1…").arg(t->description()));
    QApplication::setOverrideCursor(Qt::WaitCursor);
    setActiveLink(grbl_);   // las respuestas de la conexión ($$, $#) ya salen en la consola
    const bool ok = grbl_->connectMachine();
    QApplication::restoreOverrideCursor();
    if (!ok) {
        const QString why = grbl_->lastError();
        appendConsole(QStringLiteral("** No se pudo conectar: %1").arg(why));
        setActiveLink(simLink_);
        grbl_->deleteLater();
        grbl_ = nullptr;
        updateState();
        popup::warning(this, QStringLiteral("Conectar"), why);
        return false;
    }
    appendConsole(QStringLiteral("** Conectado: %1").arg(grbl_->name()));
    if (const int pi = portCombo_->findData(port); pi >= 0)
        portCombo_->setCurrentIndex(pi);
    compareWithProfile();
    updateState();
    if (grbl_->inAlarm())
        popup::info(this, QStringLiteral("Máquina bloqueada"),
                    QStringLiteral("GRBL arrancó bloqueado (alarma). Si la máquina tiene finales de carrera, busque el "
                                   "origen con «Origen ($H)»; si no, compruebe que nada estorba y desbloquee con «Desbloquear "
                                   "($X)»."));
    return true;
}

void CncPage::disconnectMachine()
{
    if (!grbl_)
        return;
    if (sender_->busy()) {
        popup::info(this, QStringLiteral("Desconectar"), QStringLiteral("Hay un envío en curso: deténgalo antes de desconectar."));
        return;
    }
    grbl_->disconnectMachine();
    updateState();
}

void CncPage::useSimulatedMachine()
{
    if (link_ == simLink_)
        return;
    if (sender_->busy()) {
        popup::info(this, QStringLiteral("Máquina simulada"), QStringLiteral("Hay un envío en curso: deténgalo antes de cambiar de máquina."));
        return;
    }
    if (grbl_ && grbl_->isConnected())
        grbl_->disconnectMachine();
    setActiveLink(simLink_);
}

void CncPage::setActiveLink(MachineLink *link)
{
    if (!link)
        return;
    if (link_)
        disconnect(link_, nullptr, this, nullptr);
    link_ = link;
    sender_->setLink(link_);
    calib_->setLink(link_);
    jog_->setLink(link_);
    view_->setLive(true);
    connect(link_, &MachineLink::positionChanged, this, &CncPage::updateLive);
    connect(link_, &MachineLink::stateChanged, this, &CncPage::updateState);
    connect(link_, &MachineLink::response, this, [this](const QString &line, const QString &reply, bool ok) {
        if (sender_->busy() && !consoleProgram_->isChecked() && ok)
            return;
        appendConsole(QStringLiteral("> %1\n< %2").arg(line, reply));
    });
    connect(link_, &MachineLink::message, this, [this](const QString &m) { appendConsole(QStringLiteral("<< %1").arg(m)); });
    // El jog se hace sobre la máquina activa (CalibrationPage) y el visualizador sigue su posición
    pointerOn_ = false;
    updateLive();
    updateState();
    refreshSpindleUi();
}

void CncPage::refreshMachines()
{
    if (machineCards_.size() < 2)
        return;
    const auto m = machineFn_();
    const bool real = grbl_ && link_ == grbl_;
    const bool connected = grbl_ && grbl_->isConnected();
    if (!simCardLabel_) {
        // Se buscan una vez (findChild recorre todos los hijos y esto se llama a cada paso)
        simCardLabel_ = findChild<QLabel *>(QStringLiteral("maquinaSimulada"));
        realCardLabel_ = findChild<QLabel *>(QStringLiteral("maquinaReal"));
    }
    if (auto *l = simCardLabel_)
        l->setText(real ? QStringLiteral("<b>Máquina simulada</b><br><span style='color:gray'>Disponible · clic para usarla</span>")
                        : QStringLiteral("<b>Máquina simulada</b><br><span style='color:#1E8449'>Activa</span>"
                                         " <span style='color:gray'>· ensayo</span>"));
    if (auto *l = realCardLabel_) {
        QString st;
        if (connected)
            st = QStringLiteral("<span style='color:%1'>%2</span> <span style='color:gray'>· GRBL %3%4</span>")
                     .arg(grbl_->inAlarm() ? QStringLiteral("#C0392B") : QStringLiteral("#1E8449"), grbl_->stateText(),
                          grbl_->version(), grbl_->isEmulated() ? QStringLiteral(" (emulador)") : QString());
        else
            st = QStringLiteral("<span style='color:gray'>Sin conexión · %1 baudios</span>").arg(m.baudRate);
        l->setText(QStringLiteral("<b>%1</b><br>%2").arg(QString::fromStdString(m.name).toHtmlEscaped(), st));
    }
    for (int i = 0; i < 2; ++i) {
        const bool active = (i == 0) != real;
        if (machineCards_[i]->property("activa").toBool() != active) {
            machineCards_[i]->setProperty("activa", active);
            machineCards_[i]->style()->unpolish(machineCards_[i]);
            machineCards_[i]->style()->polish(machineCards_[i]);
        }
    }
    emit machineStatusChanged(real && connected ? QStringLiteral("CNC: %1 · %2").arg(grbl_->stateText(), grbl_->name())
                              : real            ? QStringLiteral("CNC: sin conexión")
                                                : QStringLiteral("CNC: sin conexión (máquina simulada activa)"));
    connectBtn_->setText(connected ? QStringLiteral("Desconectar") : QStringLiteral("Conectar"));
    connectBtn_->setToolTip(connected ? QStringLiteral("Cerrar la conexión con la máquina")
                                      : QStringLiteral("Conectar con la CNC por el puerto elegido"));
    portCombo_->setEnabled(!connected);
    speed_->setEnabled(!real);   // la velocidad de ensayo solo vale para la máquina simulada
    settingsBtn_->setEnabled(connected);
    connInfo_->setText(connected ? grbl_->name().toHtmlEscaped()
                       : serialPortSupported()
                           ? QStringLiteral("Elija el puerto de la CNC y pulse Conectar.")
                           : QStringLiteral("<span style='color:#b9770e'>Compilado sin Qt Serial Port: solo la máquina "
                                            "simulada y el emulador.</span>"));
    if (realtimeBox_)
        realtimeBox_->setVisible(real && connected);
    refreshManualLimits();
    if (real && connected && ovLabel_) {
        const auto &s = grbl_->status();
        ovLabel_->setText(QStringLiteral("Avance <b>%1 %</b> · Husillo <b>%2 %</b> · Rápidos <b>%3 %</b>")
                              .arg(s.ovFeed)
                              .arg(s.ovSpindle)
                              .arg(s.ovRapid));
    }
}

void CncPage::compareWithProfile()
{
    if (!grbl_ || !grbl_->isConnected())
        return;
    const auto m = machineFn_();
    const auto &st = grbl_->settings();
    QStringList diff;
    auto check = [&](int id, double profile, const QString &what) {
        const auto it = st.find(id);
        if (it != st.end() && std::abs(it->second - profile) > std::max(0.5, std::abs(profile) * 0.02))
            diff << QStringLiteral("%1: perfil %2, máquina $%3=%4").arg(what).arg(profile).arg(id).arg(it->second);
    };
    check(110, m.maxFeedXY, QStringLiteral("velocidad máx. X"));
    check(112, m.maxFeedZ, QStringLiteral("velocidad máx. Z"));
    check(130, m.travelX, QStringLiteral("recorrido X"));
    check(131, m.travelY, QStringLiteral("recorrido Y"));
    check(30, m.spindleMaxRpm, QStringLiteral("husillo máx."));
    if (!diff.isEmpty())
        appendConsole(QStringLiteral("** Aviso: el perfil «%1» no coincide con la máquina (%2). Revíselo en «Ajustes de GRBL».")
                          .arg(QString::fromStdString(m.name), diff.join(QStringLiteral("; "))));
}

void CncPage::openGrblSettings()
{
    if (!grbl_ || !grbl_->isConnected())
        return;
    GrblSettingsDialog dlg(grbl_, machineFn_(), this);
    connect(&dlg, &GrblSettingsDialog::profileUpdateRequested, this, &CncPage::profileUpdateRequested);
    dlg.exec();
}

void CncPage::setSimulationSpeed(double f)
{
    const int i = speed_->findData(static_cast<int>(f));
    if (i >= 0)
        speed_->setCurrentIndex(i);
    sender_->setSpeed(f);
}

void CncPage::pushJobToView()
{
    const auto &bd = model_->workBoard();
    SimBoard b;
    b.width = bd.stockWidth;
    b.height = bd.stockHeight;
    b.thickness = bd.thickness;
    b.copper = bd.copperThickness;
    b.flip = bd.flipAxis;
    const bool dbl = bd.sides == board::Sides::Double, top = bd.singleSidedCopper == board::CopperSide::Top;
    b.copperOnTop = dbl || top;
    b.copperOnBottom = dbl || !top;
    std::vector<SimFile> job;
    for (int i = 0; i < sender_->fileCount(); ++i) {
        SimFile f;
        f.prog = sender_->program(i);
        f.tool = sender_->file(i).tool;
        f.hasTool = sender_->file(i).hasTool;
        f.side = sender_->file(i).side;
        f.toolsByLine = sender_->file(i).toolsByLine;
        job.push_back(f);
    }
    if (model_->isStandardMode()) {
        // Material base: sin cobre y con su color
        const auto top = board::materialSurfaceColor(model_->material().type);
        const auto deep = board::materialDeepColor(model_->material().type);
        b.copperOnTop = b.copperOnBottom = false;
        b.customMaterial = true;
        b.surface = QColor(top.r, top.g, top.b);
        b.deep = QColor(deep.r, deep.g, deep.b);
    }
    view_->setZScale(model_->isStandardMode() ? 1.0 : 10.0);   // material base: proporciones reales
    view_->setDefaultSide(calib_->side());
    view_->setJob(job, sender_->currentFile(), b);
    updateLive();
}

void CncPage::loadFiles(const std::vector<cam::GcodeFile> &files, const QString &source)
{
    sectionJob_ = -1;   // otro trabajo (loadSectionJob lo vuelve a fijar)
    sectionPrograms_.clear();
    sectionLineMaps_.clear();
    gcode::MotionLimits lim;
    const auto m = machineFn_();
    lim.maxRateXY = m.maxFeedXY;
    lim.maxRateZ = m.maxFeedZ;
    lim.accelXY = m.accelXY;
    lim.accelZ = m.accelZ;
    lim.junctionDeviation = m.junctionDeviation;
    sender_->setLimits(lim);
    sender_->load(files, source);
    source_ = source;
    updating_ = true;
    fileCombo_->clear();
    for (const auto &f : files)
        fileCombo_->addItem(QString::fromStdString(f.title.empty() ? f.name : f.title + " — " + f.name));
    updating_ = false;
    programInfo_->setText(QStringLiteral("<b>%1</b> · %2 archivo(s)").arg(source.toHtmlEscaped()).arg(files.size()));
    pushJobToView();
    view_->fit();
    updateState();
}

bool CncPage::loadProjectJob()
{
    calib_->invalidatePendingProbeCalibration();
    model_->setAllowSimulatedMaps(link_->isSimulated());   // un mapa simulado nunca corrige la máquina real
    const auto machine = machineFn_();
    cam::PostResult r = buildGcode(*model_, machine, defaultProgramName(*model_));
    if (!r.ok()) {
        QStringList errs;
        for (const auto &d : r.diagnostics)
            if (d.severity == Severity::Error)
                errs << QString::fromStdString(d.message);
        const int total = static_cast<int>(errs.size());
        if (total > 12) {
            errs = errs.mid(0, 12);
            errs << QStringLiteral("… y %1 más (todos en Preparar → Programa G-code)").arg(total - 12);
        }
        popup::warning(this, QStringLiteral("Cargar el trabajo"),
                       (model_->isStandardMode() ? QStringLiteral("No se puede enviar el programa G-code:\n• %1")
                                                 : QStringLiteral("No se puede generar el G-code:\n• %1"))
                           .arg(errs.join(QStringLiteral("\n• "))));
        return false;
    }
    const size_t before = r.diagnostics.size();
    const int corrected = applyCalibration(r, *model_);
    for (const auto &d : r.diagnostics)
        if (d.severity == Severity::Error) {
            popup::warning(this, QStringLiteral("Cargar el trabajo"), QString::fromStdString(d.message));
            return false;
        }
    // Archivos que no se pudieron corregir: se avisa, pero los demás sí van corregidos
    {
        QStringList uncorrected;
        for (size_t i = before; i < r.diagnostics.size(); ++i)
            if (r.diagnostics[i].severity == Severity::Warning)
                uncorrected << QString::fromStdString(r.diagnostics[i].message);
        if (!uncorrected.isEmpty()) {
            for (const auto &u : uncorrected)
                appendConsole(QStringLiteral("** ") + u);
            if (!popup::question(this, QStringLiteral("Cargar el trabajo"),
                                 QStringLiteral("Algún archivo no se puede corregir y se enviaría sin el mapa de alturas ni la "
                                                "alineación (los demás sí van corregidos):\n• %1\n\n¿Cargar el trabajo así?")
                                     .arg(uncorrected.mid(0, 8).join(QStringLiteral("\n• "))),
                                 true))
                return false;
        }
    }
    projectJob_ = true;
    loadFiles(r.files, corrected ? QStringLiteral("Trabajo del proyecto (con correcciones)")
                                 : QStringLiteral("Trabajo del proyecto (sin correcciones)"));
    appendConsole(QStringLiteral("** Trabajo cargado: %1 archivo(s); %2 con correcciones de calibración.")
                      .arg(r.files.size())
                      .arg(corrected));
    return true;
}

bool CncPage::loadSectionJob(int k)
{
    calib_->ensureShopMode();
    calib_->invalidatePendingProbeCalibration();   // otro corte: la placa ya no es la del taladrado
    const auto machine = machineFn_();
    const auto &plan = model_->sectionPlan();
    if (!model_->isStandardMode() || !plan.enabled || k < 0 || k >= static_cast<int>(plan.sections.size())) {
        popup::warning(this, QStringLiteral("Cortar la sección"), QStringLiteral("Elija una sección (Preparar → Placa por secciones)."));
        return false;
    }
    const auto &sec = plan.sections[static_cast<size_t>(k)];
    calib::RigidFit fit = sec.fit;
    if (!fit.ok) {
        // Taladrados sin medir bordes: la placa puede seguir donde se taladró (esquina en X0 Y0 y
        // sin giro), pero eso no se ha medido. Solo con confirmación expresa (por defecto, no)
        if (!plan.fiducialsDrilledNominal
            || !popup::question(this, QStringLiteral("Cortar la sección %1").arg(k + 1),
                                QStringLiteral("La sección %1 no tiene alineación medida. Los fiduciales se taladraron sin medir "
                                               "los bordes.\n\n¿Cortarla con la colocación nominal (la placa sigue donde se "
                                               "taladró: esquina en X0 Y0 y sin giro)? Lo seguro es medir antes sus "
                                               "fiduciales (Calibración → Secciones).")
                                    .arg(k + 1),
                                false)) {
            popup::warning(this, QStringLiteral("Cortar la sección"),
                           QStringLiteral("Mida antes los fiduciales de la sección %1 en esta colocación (Calibración → Secciones).")
                               .arg(k + 1));
            return false;
        }
        fit.ok = true;
        fit.t = calib::Rigid2D{};   // placa (x, y) = trabajo (x, y)
        fit.maxResidual = 0;
        appendConsole(QStringLiteral("** Sección %1 con la colocación nominal (sin medir: confirmado por el operador).").arg(k + 1));
    }
    const StandardJob job = buildStandardJob(*model_, machine);
    if (!job.job.ok()) {
        popup::warning(this, QStringLiteral("Cortar la sección"),
                       QStringLiteral("El programa tiene errores: revíselo en Preparar → Programa G-code."));
        return false;
    }
    // «Incluir lo ya hecho» (o volver a cortar una sección cortada): el reparto sin lo hecho
    bool redo = calib_->includeDone();
    SectionsView v = sectionsView(*model_, job, machine, k, redo);
    // Los avisos del plan no bloquean el envío: se dejan en la consola
    for (const auto &d : v.planDiagnostics)
        appendConsole(QStringLiteral("** Secciones: %1").arg(QString::fromStdString(d.message)));
    auto ids = sectionTrajectoryIds(v, k);
    if (ids.empty() && !redo) {
        // Nunca se bloquea: se avisa y se puede volver a cortar entera
        const SectionsView all = sectionsView(*model_, job, machine, k, true);
        if (sectionTrajectoryIds(all, k).empty()) {
            popup::info(this, QStringLiteral("Cortar la sección"),
                        QStringLiteral("La sección %1 no tiene nada que cortar (no le toca ninguna trayectoria).").arg(k + 1));
            return false;
        }
        if (!popup::question(this, QStringLiteral("Cortar la sección %1").arg(k + 1),
                             QStringLiteral("La sección %1 ya está cortada (todo lo que le toca consta como hecho).\n\n¿Volver a "
                                            "cortarla entera? Se repite el corte por encima de lo ya hecho.")
                                 .arg(k + 1),
                             false))
            return false;
        redo = true;
        v = all;
        ids = sectionTrajectoryIds(v, k);
    }
    if (redo)
        appendConsole(QStringLiteral("** Sección %1: se incluye lo ya hecho (se vuelve a cortar).").arg(k + 1));
    // Placa → trabajo de esta colocación (giro + desplazamiento medidos)
    // (los archivos de láser, además, desplazados −desfase láser↔husillo: ver calib::sectionAffine)
    // Un archivo por programa y herramienta (entre uno y otro, cambio de herramienta con su cero Z),
    // en el orden elegido: primero los programas que no se mezclan, en todas las secciones
    const auto kinds = calib::classifyPieces(v.assignment, v.programs, model_->material().thickness);
    // El plan de corte (estrategia, orden automático u orden a mano): de esta sección se corta su
    // primer tramo seguido de pasos
    std::vector<calib::CutGroup> groups;
    {
        std::vector<std::string> names;
        for (const auto &g : model_->gcodePrograms())
            names.push_back(g.name.toStdString());
        auto idsOf = [&](int s2) { return s2 == k ? ids : sectionTrajectoryIds(v, s2); };
        const auto steps = calib::cutPlanSteps(v.assignment, static_cast<int>(plan.sections.size()),
                                               plan.strategy == calib::SectionPlan::Strategy::ByOperation, noMixFlags(),
                                               plan.programOrder == calib::SectionPlan::ProgramOrder::ContinueLastTool,
                                               plan.lastCutTool, idsOf, kinds, names, plan.manualOrder);
        for (const auto &st : steps) {
            if (st.critical) {
                popup::warning(this, QStringLiteral("Cortar la sección"),
                               QStringLiteral("El plan de corte tiene un error: sección %1, «%2»: %3. Corríjalo en Preparar → Placa "
                                              "por secciones → Plan de corte.")
                                   .arg(st.g.section + 1)
                                   .arg(st.g.program < model_->gcodePrograms().size() ? model_->gcodePrograms()[st.g.program].name
                                                                                        : QString())
                                   .arg(QString::fromStdString(st.issue)));
                return false;
            }
            if (!st.issue.empty() && st.g.section == k)
                appendConsole(QStringLiteral("** Plan de corte: %1").arg(QString::fromStdString(st.issue)));
        }
        if (!steps.empty() && steps.front().g.section != k && !redo) {
            // Fuera del orden del plan: se avisa (no se bloquea; el operador elige la sección)
            const auto &n = steps.front().g;
            const QString name = n.program < model_->gcodePrograms().size() ? model_->gcodePrograms()[n.program].name : QString();
            appendConsole(QStringLiteral("** Aviso: según el plan de corte, lo siguiente era la sección %1: «%2» (Ø %3 mm). Se "
                                         "carga la sección %4.")
                              .arg(n.section + 1)
                              .arg(name)
                              .arg(n.tool, 0, 'f', 3)
                              .arg(k + 1));
        }
        bool started = false;
        for (const auto &st : steps) {
            if (st.g.section == k) {
                groups.push_back(st.g);
                started = true;
            } else if (started) {
                break;   // el resto de esta sección, después de pasos de otras (por operación)
            }
        }
        if (groups.empty()) {
            popup::info(this, QStringLiteral("Cortar la sección"),
                        QStringLiteral("La sección %1 no tiene pasos en el plan de corte.").arg(k + 1));
            return false;
        }
    }
    // Mapa de alturas de la sección: solo con «Aplicar el mapa» y un mapa válido medido en ESTA
    // colocación (sus alturas están en el trabajo de esta colocación) y con el mismo cero XY.
    // Se aplica después del ajuste de la sección (la alineación ya va en él: no se repite)
    model_->setAllowSimulatedMaps(link_->isSimulated());
    const QVector3D wcoNow = link_->workOffset();
    std::string hmWhy;
    const calib::Corrections hmc = calib::sectionCorrections(model_->calibration(), MachiningSide::Top, k, wcoNow.x(),
                                                             wcoNow.y(), link_->isConnected(), &hmWhy);
    if (!hmc.any() && !hmWhy.empty()) {
        appendConsole(QStringLiteral("** Sección %1: sin mapa de alturas (%2).").arg(k + 1).arg(QString::fromStdString(hmWhy)));
        if (!popup::question(this, QStringLiteral("Cortar la sección %1").arg(k + 1),
                             QStringLiteral("El mapa de alturas está activado pero no se aplicará a esta sección: %1.\n\n"
                                            "Mídalo en esta colocación (Calibración → Mapa de alturas, con la sección %2 "
                                            "elegida). ¿Cortar la sección sin mapa de alturas?")
                                 .arg(QString::fromStdString(hmWhy))
                                 .arg(k + 1),
                             false))
            return false;
    }
    // Láser: el ajuste está en el marco del husillo; el haz cae en husillo + desfase. Si los
    // fiduciales se marcaron con el láser, el desfase se cancela (marcas y corte usan el mismo); si
    // no, la unión depende de que esté bien calibrado
    {
        auto fileIsLaser = [&](size_t p) {
            return p < job.job.files.size()
                   && (fileUsesLaser(job.job.files[p]) || job.job.files[p].tool.type == tools::ToolType::Laser);
        };
        bool anyLaser = false, anySpindle = false;
        for (const auto &grp : groups)
            (fileIsLaser(static_cast<size_t>(grp.program)) ? anyLaser : anySpindle) = true;
        // (también si se reutiliza una alineación marcada con el láser)
        const bool laserMarked = sec.fitSource.find("(láser)") != std::string::npos;
        if (anyLaser && !laserMarked && !machine.laserOffsetKnown()
            && !popup::question(this, QStringLiteral("Cortar la sección %1").arg(k + 1),
                                QStringLiteral("La sección tiene archivos de láser y el desfase láser↔husillo no está calibrado "
                                               "(Calibración → Secciones → Desfase láser↔husillo): el haz caerá desplazado lo "
                                               "que haya entre el láser y el husillo.\n\n¿Cortarla igualmente?"),
                                false))
            return false;
        if (anySpindle && laserMarked && !machine.laserOffsetKnown()
            && !popup::question(this, QStringLiteral("Cortar la sección %1").arg(k + 1),
                                QStringLiteral("Los fiduciales de la sección se marcaron con el láser y el desfase láser↔husillo "
                                               "no está calibrado: lo que se corte con el husillo quedará desplazado.\n\n"
                                               "¿Cortarla igualmente?"),
                                false))
            return false;
        if (anyLaser)
            appendConsole(QStringLiteral("** Sección %1: archivos de láser desplazados con el desfase láser↔husillo (X %2, Y %3 mm)%4.")
                              .arg(k + 1)
                              .arg(machine.laserOffsetX, 0, 'f', 3)
                              .arg(machine.laserOffsetY, 0, 'f', 3)
                              .arg(laserMarked ? QStringLiteral("; fiduciales marcados con el láser: la unión no depende de él")
                                               : QString()));
    }
    double hmMin = 0, hmMax = 0;
    bool hmAny = false;
    std::vector<cam::GcodeFile> files;
    std::vector<calib::SectionProgram> progs;
    std::vector<std::vector<int>> maps;
    sectionFileGroups_.clear();
    for (const auto &grp : groups) {
        const size_t p = static_cast<size_t>(grp.program);
        if (p >= job.programs.size() || !job.programs[p])
            continue;
        const std::vector<int> &mine = grp.pieces;
        const auto sp = calib::sectionProgram(job.job.files[p].text, *job.programs[p], v.trajectories, v.assignment.pieces,
                                              mine, std::max(2.0, machine.safeZ));
        if (hasErrors(sp.diagnostics)) {
            popup::warning(this, QStringLiteral("Cortar la sección"), QString::fromStdString(sp.diagnostics.front().message));
            return false;
        }
        const bool laserFile = fileUsesLaser(job.job.files[p]) || job.job.files[p].tool.type == tools::ToolType::Laser;
        const auto tr = gcode::transformProgram(
            sp.text, calib::sectionAffine(fit.t, laserFile, machine.laserOffsetX, machine.laserOffsetY));
        if (hasErrors(tr.diagnostics)) {
            popup::warning(this, QStringLiteral("Cortar la sección"), QString::fromStdString(tr.diagnostics.front().message));
            return false;
        }
        std::string placedText = tr.text;
        std::vector<int> lineMap = tr.lineMap;
        if (hmc.any() && job.job.files[p].side == MachiningSide::Top) {
            const auto cp = calib::applyCorrections(tr.text, hmc);   // en el trabajo de esta colocación
            if (!cp.ok()) {
                popup::warning(this, QStringLiteral("Cortar la sección"),
                               QStringLiteral("No se puede aplicar el mapa de alturas a la sección: %1")
                                   .arg(QString::fromStdString(cp.diagnostics.front().message)));
                return false;
            }
            placedText = cp.text;
            // Línea enviada → línea del texto girado → línea del programa de la sección
            lineMap.clear();
            lineMap.reserve(cp.lineMap.size());
            for (int l : cp.lineMap)
                lineMap.push_back(l < 1                    ? 0
                                  : tr.lineMap.empty()     ? l
                                  : l <= static_cast<int>(tr.lineMap.size()) ? tr.lineMap[static_cast<size_t>(l - 1)]
                                                                             : 0);
            hmMin = hmAny ? std::min(hmMin, cp.minDz) : cp.minDz;
            hmMax = hmAny ? std::max(hmMax, cp.maxDz) : cp.maxDz;
            hmAny = true;
        }
        cam::GcodeFile f;
        const auto &src = job.job.files[p];
        f.name = "seccion" + std::to_string(k + 1) + "_" + src.name;
        // La herramienta de este grupo (la del programa con ese Ø)
        f.tool = src.tool;
        for (const auto &tl : src.toolsByLine)
            if (std::fabs(tl.second.diameter - grp.tool) < 1e-6) {
                f.tool = tl.second;
                break;
            }
        f.tool.diameter = grp.tool;
        f.hasTool = true;
        const std::string toolName = f.tool.name.empty() ? "fresa de Ø " + gcode::formatNumber(grp.tool, 3) + " mm"
                                                         : f.tool.name + " (Ø " + gcode::formatNumber(grp.tool, 3) + " mm)";
        f.firstTool = toolName;
        f.title = "Sección " + std::to_string(k + 1) + ": " + src.name + " · " + toolName + " · " + std::to_string(mine.size())
                  + " trozos";
        f.text = placedText;
        f.side = src.side;
        if (!files.empty() && std::fabs(sectionFileGroups_.back().second - grp.tool) > 1e-6) {
            // Herramienta nueva: el diálogo de cambio no deja seguir sin fijar el cero Z con ella
            // (con la misma herramienta se sigue sin pausa)
            f.toolChange = true;
            f.recalibrateZ = true;
            f.pauseTitle = "Cambio de herramienta";
            f.beforeRunning = "Cambie a " + toolName + " (" + src.name + ") y fije el Z0 con ella";
        }
        f.index = static_cast<int>(files.size());
        files.push_back(f);
        sectionFileGroups_.push_back({grp.program, grp.tool});
        progs.push_back(sp);
        maps.push_back(lineMap);
    }
    for (auto &f : files)
        f.count = static_cast<int>(files.size());
    // ¿Cabe en el recorrido real? Lo que recorre la sección (trabajo) + el desfase de trabajo =
    // posiciones de máquina. X0 Y0 puede estar en cualquier sitio: es lo que se comprueba aquí
    {
        double x0 = 1e300, y0 = 1e300, x1 = -1e300, y1 = -1e300;
        for (const auto &f : files)
            for (const auto &mv : gcode::parseProgram(f.text, gcode::MotionLimits{}).moves) {
                // (solo los destinos: el intérprete supone que se parte de X0 Y0, y no es así)
                const auto &q = mv.to;
                x0 = std::min(x0, q.x), y0 = std::min(y0, q.y), x1 = std::max(x1, q.x), y1 = std::max(y1, q.y);
            }
        const bool known = link_->isSimulated() || machine.homingAvailable;
        if (x0 <= x1 && !known) {
            appendConsole(QStringLiteral("** Sección %1: no se conoce la posición de máquina (sin búsqueda de origen): "
                                         "compruebe a ojo que la sección cabe en el recorrido.")
                              .arg(k + 1));
            popup::info(this, QStringLiteral("Cortar la sección"),
                        QStringLiteral("No se puede comprobar que la sección %1 cabe en el recorrido de la máquina: sin "
                                       "búsqueda de origen ($H) no se conoce la posición de máquina. Compruébelo a ojo moviendo "
                                       "la herramienta a las esquinas antes de enviar.")
                            .arg(k + 1));
        } else if (x0 <= x1) {
            const QVector3D wco = link_->workOffset();
            const QVector3D mpos = link_->workPosition() + wco;
            // Espacio de máquina positivo (0 … recorrido) o negativo (−recorrido … 0), según dónde está ahora
            const double ex0 = mpos.x() < -0.5 ? -machine.travelX : 0, ex1 = ex0 + machine.travelX;
            const double ey0 = mpos.y() < -0.5 ? -machine.travelY : 0, ey1 = ey0 + machine.travelY;
            const double mx0 = x0 + wco.x(), mx1 = x1 + wco.x(), my0 = y0 + wco.y(), my1 = y1 + wco.y();
            QStringList out;
            auto side = [&](double d, const QString &where) {
                if (d > 0.01)
                    out << QStringLiteral("%1 mm por %2").arg(d, 0, 'f', 1).arg(where);
            };
            side(ex0 - mx0, QStringLiteral("la izquierda (X)"));
            side(mx1 - ex1, QStringLiteral("la derecha (X)"));
            side(ey0 - my0, QStringLiteral("delante (Y)"));
            side(my1 - ey1, QStringLiteral("detrás (Y)"));
            if (!out.isEmpty()) {
                const QString msg =
                    QStringLiteral("La sección %1, en la posición medida de la placa, se sale del recorrido de la máquina: %2. "
                                   "Recorre X %3 … %4 e Y %5 … %6 (máquina) y el recorrido es X %7 … %8, Y %9 … %10. Mueva la "
                                   "placa y vuelva a medir los fiduciales.")
                        .arg(k + 1)
                        .arg(out.join(QStringLiteral(", ")))
                        .arg(mx0, 0, 'f', 1)
                        .arg(mx1, 0, 'f', 1)
                        .arg(my0, 0, 'f', 1)
                        .arg(my1, 0, 'f', 1)
                        .arg(ex0, 0, 'f', 0)
                        .arg(ex1, 0, 'f', 0)
                        .arg(ey0, 0, 'f', 0)
                        .arg(ey1, 0, 'f', 0);
                appendConsole(QStringLiteral("** ") + msg);
                if (!popup::question(this, QStringLiteral("Cortar la sección"), msg + QStringLiteral("\n\n¿Cargarla igualmente?"),
                                     false))
                    return false;
            }
        }
    }
    // No es el trabajo del proyecto: «Enviar…» no debe volver a generarlo encima de la sección
    projectJob_ = false;
    loadFiles(files, QStringLiteral("Sección %1 de %2 (%3 trozos)").arg(k + 1).arg(plan.sections.size()).arg(ids.size()));
    sectionJob_ = k;
    sectionPrograms_ = std::move(progs);
    sectionLineMaps_ = std::move(maps);
    sectionKey_ = v.programKey;
    sectionTrajectoryCount_ = v.assignment.pieces.size();
    sectionFileDone_.assign(files.size(), 0);
    appendConsole(QStringLiteral("** Sección %1 cargada: %2 trozos, giro %3°, residuo %4 mm.")
                      .arg(k + 1)
                      .arg(ids.size())
                      .arg(fit.t.angleDeg(), 0, 'f', 3)
                      .arg(fit.maxResidual, 0, 'f', 3));
    if (hmAny)
        appendConsole(QStringLiteral("** Sección %1: mapa de alturas aplicado (Z corregida de %2 a %3 mm). Fije el Z0 de la "
                                     "herramienta en su punto de referencia (X %4, Y %5).")
                          .arg(k + 1)
                          .arg(hmMin, 0, 'f', 3)
                          .arg(hmMax, 0, 'f', 3)
                          .arg(hmc.heightMap->refX, 0, 'f', 2)
                          .arg(hmc.heightMap->refY, 0, 'f', 2));
    return true;
}

bool CncPage::loadFiducialDrillJob()
{
    calib_->ensureShopMode();
    const auto machine = machineFn_();
    auto plan = model_->sectionPlan();
    if (!model_->isStandardMode() || !plan.enabled || plan.fiducials.size() != 3) {
        popup::warning(this, QStringLiteral("Taladrar los fiduciales"),
                       QStringLiteral("Active el corte por secciones y coloque los tres fiduciales en Preparar."));
        return false;
    }
    const bool nominal = !plan.firstEdges.measured;
    if (nominal && !calib_->drillWithoutEdges()) {
        popup::warning(this, QStringLiteral("Taladrar los fiduciales"),
                       QStringLiteral("Mida antes los bordes inferior e izquierdo (Calibración → Secciones): con ellos se "
                                      "sabe dónde está la placa. O marque «Taladrar sin medir bordes (suponer esquina en X0 "
                                      "Y0 y sin giro)»."));
        return false;
    }
    // Profundidad: la que necesita la bola de la sonda para tocar la pared (como mucho, atravesar)
    const auto &m = model_->material();
    const machine::ProbeConfig *p3 = nullptr;
    for (const auto &pc : machine.probes)
        if (pc.type == machine::ProbeType::Mechanical3D)
            p3 = &pc;
    const double depth = calib_->fiducialDrillDepthMm();
    for (const QString &w : calib_->drillDepthWarnings())
        appendConsole(QStringLiteral("** Taladrado: %1").arg(w));
    const double safe = std::max(2.0, machine.safeZ);
    std::vector<geo::Point> centers;
    for (const auto &f : plan.fiducials)
        centers.push_back(nominal ? f : plan.firstEdges.t.apply(f));   // placa → trabajo de la primera colocación
    // Fiduciales junto al borde de la placa o fuera del recorrido de la máquina
    QStringList near;
    for (size_t i = 0; i < plan.fiducials.size(); ++i) {
        const auto &f = plan.fiducials[i];
        const double edge = std::min({f.x, f.y, m.width - f.x, m.height - f.y}) - plan.fiducialDiameter / 2;
        if (edge < 3.0)
            near << QStringLiteral("F%1 queda a %2 mm del borde de la placa").arg(i + 1).arg(std::max(0.0, edge), 0, 'f', 1);
    }
    if (nominal) {
        // Sin 1a no se sabe dónde está la placa: se comprueba el recorrido con el cero de trabajo actual
        // (como en loadSectionJob: espacio de máquina positivo o negativo según dónde está ahora)
        if (link_->isSimulated() || machine.homingAvailable) {
            const QVector3D wco = link_->workOffset();
            const QVector3D mpos = link_->workPosition() + wco;
            const double ex0 = mpos.x() < -0.5 ? -machine.travelX : 0, ey0 = mpos.y() < -0.5 ? -machine.travelY : 0;
            for (size_t i = 0; i < centers.size(); ++i) {
                const double mx = centers[i].x + wco.x(), my = centers[i].y + wco.y();
                if (mx < ex0 - 0.01 || mx > ex0 + machine.travelX + 0.01 || my < ey0 - 0.01 || my > ey0 + machine.travelY + 0.01)
                    near << QStringLiteral("F%1 queda fuera del recorrido de la máquina").arg(i + 1);
            }
        } else {
            near << QStringLiteral("sin búsqueda de origen no se puede comprobar que los fiduciales caben en el recorrido");
        }
        if (!popup::question(
                this, QStringLiteral("Taladrar sin medir bordes"),
                QStringLiteral("Se supone que la esquina inferior izquierda de la placa está en X0 Y0 y sin giro (no se "
                               "midieron los bordes, 1a).\n\nLos fiduciales quedarán donde caigan respecto a la placa real: "
                               "todo el trabajo queda desplazado o girado lo mismo que el error de X0 Y0. Después, sin mover "
                               "la placa, hay que medir los fiduciales de la sección 1 antes de cortarla.%1\n\nEl taladrado "
                               "usa el cero Z fijado con la herramienta. ¿Cargarlo?")
                    .arg(near.isEmpty() ? QString() : QStringLiteral("\n\nAtención: ") + near.join(QStringLiteral("; ")) + QLatin1Char('.')),
                true))
            return false;
    } else if (!near.isEmpty()) {
        appendConsole(QStringLiteral("** Taladrado: %1.").arg(near.join(QStringLiteral("; "))));
    }
    // Broca (una bajada) o fresa en hélice (Calibración → Secciones)
    const calib::FiducialDrillOptions opt = calib_->drillOptions();
    Diagnostics diags;
    const std::string g = calib::fiducialDrillProgram(centers, plan.fiducialDiameter, depth, safe, opt, diags);
    for (const auto &d : diags)
        if (d.severity == Severity::Error) {
            popup::warning(this, QStringLiteral("Taladrar los fiduciales"), QString::fromStdString(d.message));
            return false;
        }
    for (const auto &d : diags)
        appendConsole(QStringLiteral("** Taladrado: %1").arg(QString::fromStdString(d.message)));
    const bool mill = opt.tool == calib::FiducialDrillOptions::Tool::EndMill;
    cam::GcodeFile f;
    f.name = "taladrar_fiduciales.nc";
    f.title = "Fiduciales del corte por secciones";
    f.text = g;
    f.tool.type = mill ? tools::ToolType::EndMill : tools::ToolType::Drill;
    f.tool.diameter = mill ? opt.toolDiameter : plan.fiducialDiameter;
    f.tool.name = (mill ? "Fresa " : "Broca ") + gcode::formatNumber(f.tool.diameter, 3) + " mm";
    f.hasTool = true;
    f.firstTool = f.tool.name;
    projectJob_ = false;   // (como en loadSectionJob: «Enviar…» envía esto, no el trabajo del proyecto)
    loadFiles({f}, QStringLiteral("Taladrado de los fiduciales"));
    sectionJob_ = -2;
    drillCenters_ = centers;
    drillNominal_ = nominal;
    appendConsole(QStringLiteral("** Taladrado de los fiduciales cargado (profundidad %1 mm%2).")
                      .arg(depth, 0, 'f', 2)
                      .arg(nominal ? QStringLiteral(", colocación nominal: esquina en X0 Y0 y sin giro") : QString()));
    return true;
}

std::vector<char> CncPage::noMixFlags() const
{
    const auto &plan = model_->sectionPlan();
    std::vector<char> f;
    for (const auto &g : model_->gcodePrograms())
        f.push_back(std::find(plan.noMixPrograms.begin(), plan.noMixPrograms.end(), g.name.toStdString())
                    != plan.noMixPrograms.end());
    return f;
}

void CncPage::noteLastCut(int file)
{
    if (file < 0 || file >= static_cast<int>(sectionFileGroups_.size()))
        return;
    // La herramienta montada es la de este archivo (aunque se interrumpa): la sección siguiente
    // empieza con ella
    auto plan = model_->sectionPlan();
    const auto &g = sectionFileGroups_[static_cast<size_t>(file)];
    if (plan.lastCutProgram == g.first && std::fabs(plan.lastCutTool - g.second) < 1e-9)
        return;
    plan.lastCutProgram = g.first;
    plan.lastCutTool = g.second;
    model_->setSectionPlan(plan);
}

void CncPage::markSectionProgress(int file, bool finished)
{
    if (sectionJob_ == -2) {
        if (finished) {
            auto plan = model_->sectionPlan();
            plan.fiducialsDrilled = true;
            plan.fiducialsDrilledNominal = drillNominal_;
            model_->setSectionPlan(plan);
            appendConsole(QStringLiteral("** Fiduciales taladrados."));
            calib_->fiducialsDrilled(drillCenters_, drillNominal_);
        }
        return;
    }
    if (sectionJob_ < 0 || file < 0 || file >= static_cast<int>(sectionPrograms_.size()) || sectionFileDone_[static_cast<size_t>(file)])
        return;
    noteLastCut(file);
    const auto &sp = sectionPrograms_[static_cast<size_t>(file)];
    std::vector<char> confirmed(sp.lineTrajectory.size(), 0);
    if (finished) {
        confirmed.assign(confirmed.size(), 1);
        sectionFileDone_[static_cast<size_t>(file)] = 1;
    } else if (sender_->currentFile() == file) {
        // Interrumpido: solo lo que GRBL confirmó (las líneas del archivo enviado → las del programa de la sección)
        const auto &map = sectionLineMaps_[static_cast<size_t>(file)];
        for (const auto &row : sender_->rows()) {
            if (row.state != SenderRow::Done)
                continue;
            const int orig = map.empty() ? row.line : (row.line >= 1 && row.line <= static_cast<int>(map.size()) ? map[static_cast<size_t>(row.line - 1)] : 0);
            if (orig >= 1 && orig <= static_cast<int>(confirmed.size()))
                confirmed[static_cast<size_t>(orig - 1)] = 1;
        }
        // Una línea partida en varias (arcos XZ/YZ girados) solo cuenta si se confirmaron todas
        for (const auto &row : sender_->rows()) {
            if (row.state == SenderRow::Done)
                continue;
            const int orig = map.empty() ? row.line : (row.line >= 1 && row.line <= static_cast<int>(map.size()) ? map[static_cast<size_t>(row.line - 1)] : 0);
            if (orig >= 1 && orig <= static_cast<int>(confirmed.size()))
                confirmed[static_cast<size_t>(orig - 1)] = 0;
        }
    }
    const auto ids = calib::trajectoriesConfirmed(sp, confirmed);
    auto plan = model_->sectionPlan();
    if (plan.programKey != sectionKey_ || plan.done.size() != sectionTrajectoryCount_) {
        plan.done.assign(sectionTrajectoryCount_, 0);   // primera sección (o programas nuevos)
        plan.programKey = sectionKey_;
    }
    for (int id : ids)
        if (id >= 0 && id < static_cast<int>(plan.done.size()))
            plan.done[static_cast<size_t>(id)] = 1;
    const bool all = std::all_of(sectionFileDone_.begin(), sectionFileDone_.end(), [](char d) { return d != 0; });
    if (all && sectionJob_ < static_cast<int>(plan.sections.size()))
        plan.sections[static_cast<size_t>(sectionJob_)].cut = true;
    model_->setSectionPlan(plan);
    appendConsole(finished ? QStringLiteral("** Sección %1: %2 trozos hechos.").arg(sectionJob_ + 1).arg(ids.size())
                           : QStringLiteral("** Sección %1 interrumpida: %2 trozos confirmados enteros se marcan hechos; "
                                            "el resto se cortará al volver a cargar la sección.")
                                 .arg(sectionJob_ + 1)
                                 .arg(ids.size()));
}

bool CncPage::confirmFile(int index)
{
    const auto &f = sender_->file(index);
    if (popup::automaticAnswers()) {
        popup::lastMessages() << QStringLiteral("Lista de seguridad: ") + QString::fromStdString(f.name);
        return true;
    }
    SafetyChecklistDialog dlg(f, fileUsesLaser(f), link_->isSimulated(), this);
    return dlg.exec() == QDialog::Accepted;
}

bool CncPage::startJob()
{
    if (sender_->fileCount() == 0) {
        popup::info(this, QStringLiteral("Enviar"), QStringLiteral("Cargue antes el trabajo del proyecto o un archivo de G-code."));
        return false;
    }
    if (sender_->busy())
        return false;
    if (link_->inAlarm()) {
        popup::warning(this, QStringLiteral("Enviar"), QStringLiteral("La máquina está en alarma: desbloquéela ($X) y revise la posición."));
        return false;
    }
    // Avisos de calibración (el mapa de alturas desactivado es crítico)
    if (projectJob_) {
        cam::PostResult pr;
        pr.files = sender_->files();
        if (!confirmCalibrationNotices(this, calibrationNotices(pr, *model_), QStringLiteral("Enviar el trabajo")))
            return false;
    }
    int index = sender_->currentFile();
    if (sender_->state() == JobSender::State::Finished || sender_->state() == JobSender::State::Stopped
        || sender_->state() == JobSender::State::Error)
        index = std::max(0, index);
    if (!confirmFile(index))
        return false;
    return beginFile(index);
}

bool CncPage::beginFile(int index)
{
    if (link_ == simLink_)
        simLink_->mountTool();   // máquina simulada: la sonda 3D no corta
    if (!link_->isSimulated() && !link_->isConnected()) {
        popup::warning(this, QStringLiteral("Enviar"), QStringLiteral("La máquina no está conectada."));
        return false;
    }
    if (pointerOn_)
        setLaserPointer(false);
    if (!ensureModeFor(sender_->file(index)))
        return false;
    pendingFile_ = -1;
    calib_->setSide(sender_->file(index).side);   // la calibración sigue a la cara que se mecaniza
    appendConsole(QStringLiteral("** Enviando %1").arg(QString::fromStdString(sender_->file(index).name)));
    return sender_->startFile(index);
}

bool CncPage::openSendDialog()
{
    if (pendingFile_ >= 0 && !sender_->busy())
        return resumePending();   // pausa entre archivos con la ventana cerrada: se vuelve a ella
    if (sender_->busy()) {
        popup::info(this, QStringLiteral("Enviar a la CNC"), QStringLiteral("Ya se está enviando un trabajo: páuselo o deténgalo antes."));
        return false;
    }
    if (!link_->isSimulated() && !link_->isConnected()) {
        popup::warning(this, QStringLiteral("Enviar a la CNC"),
                       QStringLiteral("La máquina no está conectada: conéctela en la columna Máquinas o use la máquina simulada."));
        return false;
    }
    if (link_->inAlarm()) {
        popup::warning(this, QStringLiteral("Enviar a la CNC"), QStringLiteral("La máquina está en alarma: desbloquéela ($X) y revise la posición."));
        return false;
    }
    // El trabajo del proyecto se vuelve a generar (correcciones y secuencia al día). En modo
    // Sender estándar son los programas G-code del proyecto (con errores de GRBL no se carga).
    const bool projectWork = model_->isStandardMode() ? !model_->gcodePrograms().isEmpty() : model_->operationCount() > 0;
    if (projectWork && (projectJob_ || sender_->fileCount() == 0) && !loadProjectJob())
        return false;
    if (sender_->fileCount() == 0) {
        popup::info(this, QStringLiteral("Enviar a la CNC"),
                    model_->isStandardMode()
                        ? QStringLiteral("No hay trabajo: abra el programa G-code en Preparar → Programa G-code.")
                        : QStringLiteral("No hay trabajo: cree operaciones en la pestaña Operaciones o abra un archivo de G-code."));
        return false;
    }
    SendJobDialog::Job job;
    job.source = source_;
    job.files = sender_->files();
    job.project = projectJob_;
    job.machine = link_->isSimulated() ? QString::fromStdString(machineFn_().name)
                                       : QStringLiteral("%1 — %2").arg(QString::fromStdString(machineFn_().name), link_->name());
    job.simulated = link_->isSimulated();
    SendJobDialog dlg(model_, job, [this](SendJobDialog::Job &j) {
        if (!loadProjectJob())
            return false;
        j.files = sender_->files();
        j.source = source_;
        return true;
    }, this);
    bool go;
    if (popup::automaticAnswers()) {
        popup::lastMessages() << QStringLiteral("Enviar a la CNC: ") + dlg.noticeTexts().join(QStringLiteral(" | "));
        if (sendDialogHandler_) {
            go = sendDialogHandler_(dlg);
        } else {
            dlg.checkAll();
            go = dlg.canSend();
        }
    } else {
        go = dlg.exec() == QDialog::Accepted;
    }
    if (!go)
        return false;
    return beginFile(0);
}

void CncPage::pauseOrResume()
{
    if (sender_->state() == JobSender::State::Running)
        sender_->pause();
    else if (sender_->state() == JobSender::State::Paused)
        sender_->resume();
}

void CncPage::stopJob()
{
    if (pendingFile_ >= 0 && !sender_->busy()) {
        appendConsole(QStringLiteral("** Trabajo detenido en la pausa antes del archivo %1 de %2.")
                          .arg(pendingFile_ + 1)
                          .arg(sender_->fileCount()));
        pendingFile_ = -1;
        updateState();
        return;
    }
    sender_->stop();
}

bool CncPage::laserRefHoleWork(board::MachiningSide side, double &x, double &y) const
{
    for (const auto &op : model_->operations()) {
        if (!op.spec.enabled || op.spec.type != cam::OperationType::LaserRefHole)
            continue;
        const auto &b = model_->workBoard();
        geo::Point p = board::machiningTransform(b, side).apply(cam::laserRefHolePosition(op.spec, b));
        // El agujero se taladró con el G-code corregido: su posición real lleva la alineación
        const auto &cal = model_->calibration();
        if (cal.settings.align != calib::AlignMethod::None)
            if (const auto *t = calib::alignmentFor(cal, side))
                p = t->apply(p);
        x = p.x;
        y = p.y;
        return true;
    }
    return false;
}

bool CncPage::resumePending()
{
    if (pendingFile_ < 0 || sender_->busy())
        return false;
    continuePending();
    return true;
}

void CncPage::bindKeyboardCheck(QCheckBox *c)
{
    if (!c)
        return;
    c->setChecked(keyboardJog_);
    if (keysInfo_)
        c->setToolTip(c->toolTip() + QStringLiteral("\n") + keysInfo_->text());
    connect(c, &QCheckBox::toggled, this, &CncPage::setKeyboardJog);
}

void CncPage::onFileFinished(int index)
{
    markSectionProgress(index, true);   // corte por secciones: ese archivo, hecho
    if (index + 1 >= sender_->fileCount()) {
        pendingFile_ = -1;
        calib_->followSequence();
        appendConsole(QStringLiteral("** Trabajo terminado."));
        popup::info(this, QStringLiteral("Trabajo terminado"),
                    QStringLiteral("Se enviaron los %1 archivo(s). Apague el husillo, aspire el polvo y retire la placa con "
                                   "cuidado.")
                        .arg(sender_->fileCount()));
        return;
    }
    pendingFile_ = index + 1;
    pendingFlipDone_ = false;
    pendingFlipFresh_ = true;
    pendingZSet_ = false;
    pendingLaserSet_ = false;
    pendingLaserFresh_ = true;
    if (link_ == simLink_ && sender_->file(index + 1).toolChange)
        simLink_->simulateToolChange(((index + 1) % 2) ? 1.37 : -0.84);   // otra longitud de herramienta
    continuePending();
}

void CncPage::continuePending()
{
    const int next = pendingFile_;
    if (next <= 0 || next >= sender_->fileCount()) {
        pendingFile_ = -1;
        updateState();
        return;
    }
    auto postponed = [this, next] {
        appendConsole(QStringLiteral("** Pausa antes del archivo %1 de %2: ventana cerrada sin perder lo hecho. Pulse "
                                     "«Reanudar» para volver a ella.")
                          .arg(next + 1)
                          .arg(sender_->fileCount()));
        updateState();
    };
    auto stopped = [this, next] {
        appendConsole(QStringLiteral("** Trabajo detenido antes del archivo %1 de %2.").arg(next + 1).arg(sender_->fileCount()));
        pendingFile_ = -1;
        updateState();
    };
    cam::GcodeFile nf = sender_->file(next);
    // Corte por secciones con la misma herramienta que el archivo anterior: se sigue sin pausa
    if (sectionJob_ >= 0 && !nf.toolChange && !nf.recalibrateZ && !nf.sideChange) {
        appendConsole(QStringLiteral("** Misma herramienta: sigue con %1 sin pausa.").arg(QString::fromStdString(nf.name)));
        pendingFile_ = -1;
        updating_ = true;
        fileCombo_->setCurrentIndex(next);
        updating_ = false;
        sender_->startFile(next);
        pushJobToView();
        updateState();
        return;
    }
    // Doble cara: antes del primer archivo de la otra cara, volteo guiado y fiduciales
    if (!pendingFlipDone_ && (nf.sideChange || nf.side != sender_->file(next - 1).side)) {
        FlipDialog flip(model_, calib_, link_, machineFn_(), this, pendingFlipFresh_);
        pendingFlipFresh_ = false;   // al volver a abrirla se conserva lo medido
        bindKeyboardCheck(flip.keyboardCheck());
        bool ok;
        if (popup::automaticAnswers())
            ok = flipHandler_ ? flipHandler_(flip) : flip.tryContinue();
        else
            ok = flip.exec() == QDialog::Accepted;
        if (!ok) {
            if (flip.postponed())
                postponed();
            else
                stopped();
            return;
        }
        pendingFlipDone_ = true;
        appendConsole(QStringLiteral("** Volteo: %1.").arg(flip.summary()));
    }
    calib_->setSide(nf.side);
    // La máquina, en el modo del archivo siguiente (láser: el puntero ya funciona en la pausa)
    if (!ensureModeFor(nf)) {
        appendConsole(QStringLiteral("** El modo de la máquina no coincide con el archivo %1: cámbielo y pulse «Reanudar».")
                          .arg(next + 1));
        updateState();
        return;
    }
    ToolChangeDialog dlg(nf, machineFn_(), link_, this);
    {
        // Punto de referencia: donde se fija el cero Z de la herramienta nueva (el del mapa de alturas)
        const QPointF ref = calib_->referencePoint(nf.side);
        const bool hm = model_->calibration().side(nf.side).heightMap.measured();
        dlg.setReferencePoint(ref.x(), ref.y(),
                              hm ? QStringLiteral("referencia del mapa de alturas")
                                 : QStringLiteral("referencia prevista del mapa de alturas"));
        dlg.setAutoGoToReference(true);
        dlg.setZCalibrated(pendingZSet_);
        // Láser: origen X0 Y0 con el agujero de referencia (se va primero a él)
        double lx, ly;
        // (en el corte por secciones no: la alineación es la de la sección, no el origen ni los bordes del láser)
        if (nf.tool.type == tools::ToolType::Laser && sectionJob_ < 0) {
            if (laserMode())
                dlg.setLaserPointer(machineFn_().laserPointerS);
            if (laserRefHoleWork(nf.side, lx, ly)) {
                dlg.setLaserOrigin(lx, ly);
                dlg.setLaserOriginSet(pendingLaserSet_);
                dlg.setReferencePoint(lx, ly, QStringLiteral("agujero de referencia del láser"));
            }
            // Bordes marcados con el haz: al empezar la pausa se olvidan los de antes (otra placa u otro montaje)
            const auto side = nf.side;
            if (pendingLaserFresh_ && model_->calibration().side(side).laserEdges.measured) {
                auto sc = model_->calibration().side(side);
                sc.laserEdges = calib::EdgeResult();
                sc.laserEdgeDate.clear();
                model_->setSideCalibration(side, sc);
            }
            pendingLaserFresh_ = false;
            const auto &b = model_->workBoard();
            const calib::EdgeResult prev = model_->calibration().side(side).laserEdges;
            dlg.setLaserEdges(b.stockWidth, b.stockHeight, nf.tool.tipDiameter,
                              [this, side](const calib::EdgeResult &r) {
                                  auto sc = model_->calibration().side(side);
                                  sc.laserEdges = r;
                                  sc.laserEdgeDate = r.measured ? QDateTime::currentDateTime()
                                                                      .toString(QStringLiteral("yyyy-MM-dd HH:mm"))
                                                                      .toStdString()
                                                                : std::string();
                                  model_->setSideCalibration(side, sc);
                              },
                              prev.measured ? &prev : nullptr);
        }
    }
    bindKeyboardCheck(dlg.keyboardCheck());
    bool go;
    if (popup::automaticAnswers()) {
        dlg.goToReference();   // pruebas: no hay ventana que se muestre
        go = toolChangeHandler_ ? toolChangeHandler_(dlg) : dlg.tryContinue();
    } else {
        go = dlg.exec() == QDialog::Accepted;
    }
    if (dlg.pointerOn())
        dlg.setPointer(false);   // pruebas: sin exec() no pasa por done()
    pendingZSet_ = pendingZSet_ || dlg.zCalibrated();
    pendingLaserSet_ = pendingLaserSet_ || dlg.laserOriginSet();
    if (dlg.laserOriginSet() && dlg.laserEdgesDone())
        pendingLaserSet_ = true;
    if (!go) {
        if (dlg.postponed())
            postponed();
        else
            stopped();
        return;
    }
    // Trabajo del proyecto: se vuelve a generar antes de seguir, con lo medido en la
    // pausa (alineación tras el volteo, un mapa de alturas nuevo…)
    if (projectJob_) {
        const int count = sender_->fileCount();
        if (!loadProjectJob() || sender_->fileCount() != count) {
            popup::warning(this, QStringLiteral("Pausa entre archivos"),
                           QStringLiteral("No se pudo volver a generar el trabajo con las correcciones (el trabajo "
                                          "cambió). Cárguelo de nuevo y envíe desde el archivo %1.")
                               .arg(next + 1));
            pendingFile_ = -1;
            updateState();
            return;
        }
        sender_->showFile(next);
        nf = sender_->file(next);
        appendConsole(QStringLiteral("** Archivos siguientes regenerados con las correcciones actuales."));
    } else if (pendingFlipDone_ && nf.side != sender_->file(next - 1).side) {
        appendConsole(QStringLiteral("** G-code externo: la alineación medida no se aplica (se envía tal cual)."));
    }
    pendingFile_ = -1;
    updating_ = true;
    fileCombo_->setCurrentIndex(next);
    updating_ = false;
    if (!confirmFile(next)) {
        updateState();
        return;
    }
    appendConsole(QStringLiteral("** Enviando %1").arg(QString::fromStdString(nf.name)));
    sender_->startFile(next);
    pushJobToView();
    updateState();
}

void CncPage::updateLive()
{
    const bool fromProgram = sender_->busy() || sender_->state() == JobSender::State::FileDone
                             || sender_->state() == JobSender::State::Finished;
    cam::Point3 pos;
    size_t done = 0;
    bool on = false;
    if (fromProgram) {
        pos = sender_->position();
        done = sender_->completedMoves();
        on = sender_->spindleOn();
    } else {
        const QVector3D p = link_->workPosition();
        pos = {p.x(), p.y(), p.z()};
        on = link_->spindleRunning();
    }
    view_->setLivePosition(pos, done, on);
    const QVector3D w = link_->workPosition(), o = link_->workOffset();
    work_->setText(QStringLiteral("X %1   Y %2   Z %3").arg(num(pos.x), num(pos.y), num(pos.z)));
    tile_[0]->setText(num(pos.x));
    tile_[1]->setText(num(pos.y));
    tile_[2]->setText(num(pos.z));
    refreshSpindleButton();
    machinePos_->setText(QStringLiteral("Máquina: X %1  Y %2  Z %3 · origen G54: X %4 Y %5 Z %6")
                             .arg(num(w.x() + o.x()), num(w.y() + o.y()), num(w.z() + o.z()))
                             .arg(num(o.x()), num(o.y()), num(o.z())));
    for (auto *t : tile_)
        t->setToolTip(machinePos_->text());
    if (sender_->fileCount() > 0) {
        const int sent = sender_->sentRows(), n = static_cast<int>(sender_->rows().size());
        progress_->setText(QStringLiteral("Archivo %1 de %2 · orden %3 de %4 · %5 / %6")
                               .arg(sender_->currentFile() + 1)
                               .arg(sender_->fileCount())
                               .arg(sent)
                               .arg(n)
                               .arg(QString::fromStdString(gcode::formatDuration(sender_->elapsed())),
                                    QString::fromStdString(gcode::formatDuration(sender_->total()))));
        if (sender_->busy() && sent > 0)
            program_->scrollTo(table_->index(sent - 1, 0), QAbstractItemView::PositionAtCenter);
        const double tot = sender_->total();
        bar_->setValue(tot > 0 ? static_cast<int>(1000.0 * std::clamp(sender_->elapsed() / tot, 0.0, 1.0)) : 0);
        remaining_->setText(tot > 0 ? QStringLiteral("%1 %  ·  restan %2")
                                          .arg(static_cast<int>(100.0 * std::clamp(sender_->elapsed() / tot, 0.0, 1.0)))
                                          .arg(QString::fromStdString(gcode::formatDuration(std::max(0.0, tot - sender_->elapsed()))))
                                    : QString());
    } else {
        bar_->setValue(0);
        remaining_->clear();
    }
    updateState();
}

double CncPage::stepValue() const
{
    bool ok = false;
    double v = QLocale().toDouble(step_->currentText().trimmed(), &ok);
    if (!ok)
        v = step_->currentText().trimmed().toDouble(&ok);
    return ok && v > 0 ? std::min(v, 100.0) : 1.0;
}

void CncPage::refreshManualLimits()
{
    if (!spindleRpm_)
        return;
    const auto m = machineFn_();
    manualFeed_->setMaximum(std::max(10, static_cast<int>(m.maxFeedXY)));
    simLink_->setRapidRates(m.maxFeedXY, m.maxFeedZ);
    calib_->setManualFeed(manualFeed_->value());
    refreshSpindleUi();
}

void CncPage::refreshSpindleButton()
{
    if (!spindleBtn_)
        return;
    const bool on = link_ && link_->spindleRunning() && !pointerOn_;
    if (spindleBtn_->isChecked() != on)
        spindleBtn_->setChecked(on);
    spindleBtn_->setText(on ? QStringLiteral("Apagar") : QStringLiteral("Encender"));
    const bool ready = link_ && link_->isConnected() && !sender_->busy();
    spindleBtn_->setEnabled(ready && !pointerOn_);
    if (laserModeBtn_) {
        laserModeBtn_->setEnabled(ready && !(link_ && link_->spindleRunning()));
        pointerBtn_->setEnabled(ready && (pointerOn_ || !(link_ && link_->spindleRunning())));
        if (pointerOn_ && link_ && !link_->spindleRunning())
            pointerOn_ = false;   // la máquina lo apagó (M5 de un programa, reinicio…)
        if (pointerBtn_->isChecked() != pointerOn_)
            pointerBtn_->setChecked(pointerOn_);
    }
}

bool CncPage::laserMode() const
{
    if (!link_ || link_->isSimulated() || link_ != grbl_)
        return simLaserMode_;
    const auto &s = grbl_->settings();
    const auto it = s.find(32);
    return it != s.end() && it->second > 0.5;
}

void CncPage::refreshSpindleUi()
{
    if (!spindleRpm_)
        return;
    const auto m = machineFn_();
    const bool laser = laserMode();
    {
        const QSignalBlocker b(spindleRpm_);
        if (laser) {
            spindleRpm_->setRange(1, 100);
            spindleRpm_->setSingleStep(1);
            spindleRpm_->setSuffix(QStringLiteral(" %"));
            spindleRpm_->setValue(std::clamp(laserPercent_, 1, 100));
            spindleRpm_->setToolTip(QStringLiteral("Potencia del láser al encenderlo a mano (%% de S %1, la máxima del "
                                                   "láser). Para centrar o enfocar use «Puntero».")
                                        .arg(m.effectiveLaserMaxS(), 0, 'f', 0));
        } else {
            const int maxRpm = std::max(100, static_cast<int>(m.spindleMaxRpm));
            spindleRpm_->setRange(100, maxRpm);
            spindleRpm_->setSingleStep(500);
            spindleRpm_->setSuffix(QStringLiteral(" RPM"));
            spindleRpm_->setValue(std::clamp(spindleValue_, 100, maxRpm));
            spindleRpm_->setToolTip(QStringLiteral("Velocidad del husillo al encenderlo a mano (como mucho, la máxima de la máquina)"));
        }
    }
    spindleLabel_->setText(laser ? QStringLiteral("Láser:") : QStringLiteral("Husillo:"));
    spindleBtn_->setIcon(icons::icon(laser ? QStringLiteral("laser") : QStringLiteral("bolt")));
    spindleBtn_->setToolTip(laser ? QStringLiteral("Encender (M3) o apagar (M5) el láser a la potencia indicada")
                                  : QStringLiteral("Encender (M3) o apagar (M5) el husillo"));
    if (laserModeBtn_) {
        if (laserModeBtn_->isChecked() != laser)
            laserModeBtn_->setChecked(laser);
        laserModeBtn_->setText(laser ? QStringLiteral("Modo láser ($32=1)") : QStringLiteral("Modo láser"));
        pointerBtn_->setVisible(laser);
        pointerBtn_->setToolTip(QStringLiteral("Puntero: enciende el láser a S %1 (potencia mínima visible) para centrarlo "
                                               "o enfocar. Use gafas de protección.")
                                    .arg(m.laserPointerS, 0, 'f', 0));
    }
    refreshSpindleButton();
}

bool CncPage::setLaserMode(bool on, bool ask)
{
    if (!link_ || sender_->busy())
        return false;
    if (laserMode() == on) {
        refreshSpindleUi();
        return true;
    }
    if (link_->spindleRunning()) {
        popup::warning(this, QStringLiteral("Modo láser"), QStringLiteral("Apague antes el husillo o el láser (M5)."));
        return false;
    }
    const auto m = machineFn_();
    if (ask && !popup::question(this, QStringLiteral("Modo láser"),
                                on ? QStringLiteral("¿Activar el modo láser de GRBL ($32=1)?%1\n\nCon el modo láser, "
                                                    "«Encender» enciende el láser (potencia en %) en lugar del husillo. "
                                                    "Use gafas de protección.")
                                         .arg(m.laserSharesSpindleMax ? QString()
                                                                      : QStringLiteral(" También $30 = %1.")
                                                                            .arg(m.laserMaxS, 0, 'f', 0))
                                   : QStringLiteral("¿Desactivar el modo láser de GRBL ($32=0) para volver a fresar?%1")
                                         .arg(m.laserSharesSpindleMax ? QString()
                                                                      : QStringLiteral(" También $30 = %1.")
                                                                            .arg(m.spindleMaxRpm, 0, 'f', 0)),
                                false, true))
        return false;
    if (link_ == grbl_ && grbl_ && !link_->isSimulated()) {
        QString error;
        if (!grbl_->writeSetting(32, on ? 1 : 0, &error)
            || (!m.laserSharesSpindleMax && !grbl_->writeSetting(30, on ? m.laserMaxS : m.spindleMaxRpm, &error))) {
            popup::warning(this, QStringLiteral("Modo láser"), QStringLiteral("GRBL no aceptó el cambio: %1").arg(error));
            refreshSpindleUi();
            return false;
        }
    } else {
        simLaserMode_ = on;
    }
    appendConsole(on ? QStringLiteral("** Modo láser activado ($32=1).") : QStringLiteral("** Modo láser desactivado ($32=0)."));
    refreshSpindleUi();
    return true;
}

bool CncPage::ensureModeFor(const cam::GcodeFile &f)
{
    const auto m = machineFn_();
    if (!m.autoLaserMode || !link_ || !link_->isConnected())
        return true;
    const bool need = fileUsesLaser(f);
    if (laserMode() == need)
        return true;
    if (pointerOn_)
        setLaserPointer(false);
    // La primera vez en la sesión se pregunta; después se cambia solo (queda en la consola)
    const bool ask = !laserAsked_;
    if (!setLaserMode(need, ask))
        return false;
    laserAsked_ = true;
    return true;
}

bool CncPage::setLaserPointer(bool on)
{
    if (!link_ || sender_->busy() || !link_->isConnected())
        return false;
    QString reply;
    if (!on) {
        pointerOn_ = false;
        const bool ok = link_->sendSync(QStringLiteral("M5"), &reply);
        refreshSpindleUi();
        return ok;
    }
    if (!laserMode()) {
        popup::warning(this, QStringLiteral("Puntero láser"),
                       QStringLiteral("El puntero solo funciona en modo láser ($32=1): con el husillo, M3 lo haría girar."));
        return false;
    }
    const double s = machineFn_().laserPointerS;
    if (!link_->sendSync(QStringLiteral("M3 S%1").arg(s, 0, 'f', 0), &reply)) {
        popup::warning(this, QStringLiteral("Puntero láser"), reply);
        return false;
    }
    pointerOn_ = true;
    appendConsole(QStringLiteral("** Puntero láser encendido (S %1). Use gafas de protección.").arg(s, 0, 'f', 0));
    refreshSpindleUi();
    return true;
}

void CncPage::toggleSpindle()
{
    if (!link_ || sender_->busy()) {
        refreshSpindleButton();
        return;
    }
    QString reply;
    if (!link_->spindleRunning() && laserMode()) {
        // Modo láser: potencia en %, convertida a la S del láser (nunca RPM)
        const int pct = spindleRpm_->value();
        const double s = std::round(pct / 100.0 * machineFn_().effectiveLaserMaxS());
        if (!popup::question(this, QStringLiteral("Encender el láser"),
                             QStringLiteral("El láser se encenderá al %1 % (S %2) y quemará lo que tenga debajo.\n\n"
                                            "• Lleva puestas las gafas para la longitud de onda del láser.\n"
                                            "• No hay nada inflamable bajo el haz.\n\n¿Encenderlo?")
                                 .arg(pct)
                                 .arg(s, 0, 'f', 0),
                             true)) {
            refreshSpindleButton();
            return;
        }
        if (!link_->sendSync(QStringLiteral("M3 S%1").arg(s, 0, 'f', 0), &reply))
            popup::warning(this, QStringLiteral("Encender el láser"), reply);
        refreshSpindleButton();
        return;
    }
    if (!link_->spindleRunning()) {
        const int rpm = spindleRpm_->value();
        if (!popup::question(this, QStringLiteral("Encender el husillo"),
                             QStringLiteral("El husillo girará a %1 RPM.\n\n• La fresa está bien apretada en la pinza.\n"
                                            "• No toca la placa ni nada que la frene.\n• Manos, cables y objetos lejos de "
                                            "la herramienta.\n\n¿Seguro que quiere encenderlo?")
                                 .arg(rpm),
                             true)) {
            refreshSpindleButton();
            return;
        }
        if (!link_->sendSync(QStringLiteral("M3 S%1").arg(rpm), &reply))
            popup::warning(this, QStringLiteral("Encender el husillo"), reply);
    } else if (!link_->sendSync(QStringLiteral("M5"), &reply)) {
        popup::warning(this, QStringLiteral("Apagar el husillo"), reply);
    }
    refreshSpindleButton();
}

void CncPage::homeMachine()
{
    calib_->invalidatePendingProbeCalibration();   // la búsqueda de origen cambia las coordenadas de máquina
    if (sender_->busy() || !link_)
        return;
    if (!link_->isSimulated() && grbl_ && grbl_->settings().count(22) && grbl_->settings().at(22) < 0.5) {
        popup::warning(this, QStringLiteral("Home de la máquina"),
                       QStringLiteral("La búsqueda de origen está desactivada en GRBL ($22 = 0). Si la máquina tiene "
                                      "finales de carrera, actívela en «Ajustes de GRBL ($$)…»."));
        return;
    }
    if (!popup::question(this, QStringLiteral("Home de la máquina"),
                         QStringLiteral("La máquina buscará su origen moviéndose hasta los finales de carrera ($H). "
                                        "Retire la herramienta de la placa y compruebe que nada estorba. ¿Continuar?"),
                         true))
        return;
    QString reply;
    if (!link_->sendSync(QStringLiteral("$H"), &reply, 120000))
        popup::warning(this, QStringLiteral("Home de la máquina"), reply);
}

void CncPage::updateState()
{
    refreshMachines();
    QString st;
    switch (sender_->state()) {
    case JobSender::State::Idle: st = QStringLiteral("En reposo"); break;
    case JobSender::State::Running: st = QStringLiteral("Enviando"); break;
    case JobSender::State::Paused: st = QStringLiteral("En pausa"); break;
    case JobSender::State::FileDone:
        st = pendingFile_ >= 0 ? QStringLiteral("Pausa entre archivos: falta continuar con el archivo %1").arg(pendingFile_ + 1)
                               : QStringLiteral("Archivo terminado: cambio de herramienta");
        break;
    case JobSender::State::Finished: st = QStringLiteral("Trabajo terminado"); break;
    case JobSender::State::Stopped: st = QStringLiteral("Detenido"); break;
    case JobSender::State::Error: st = QStringLiteral("Error"); break;
    }
    QString bg = QStringLiteral("#F6E6D8"), fg = QStringLiteral("#8A4F22");
    switch (sender_->state()) {
    case JobSender::State::Running: bg = QStringLiteral("#DDF3E8"); fg = QStringLiteral("#1D6B45"); break;
    case JobSender::State::Paused:
    case JobSender::State::FileDone: bg = QStringLiteral("#FFF1D6"); fg = QStringLiteral("#8A5A00"); break;
    case JobSender::State::Error: bg = QStringLiteral("#FBE0DD"); fg = QStringLiteral("#B3261E"); break;
    default: break;
    }
    QString machineState;
    if (!link_->isSimulated()) {
        machineState = link_->stateText();
        if (!link_->isConnected()) {
            st = QStringLiteral("Sin conexión");
            bg = QStringLiteral("#EEF0F3");
            fg = QStringLiteral("#5B6475");
        } else if (!sender_->busy() && sender_->state() != JobSender::State::Error) {
            st = machineState;   // lo que dice GRBL: En reposo, Moviendo a mano, En pausa…
        }
    }
    if (link_->inAlarm()) {
        st = QStringLiteral("ALARMA: desbloquee con $X");
        bg = QStringLiteral("#FBE0DD");
        fg = QStringLiteral("#B3261E");
    }
    state_->setText(QStringLiteral("<b>%1</b> &nbsp; <span style='background:%2; color:%3; font-weight:700'>&nbsp;%4&nbsp;</span>%5")
                        .arg(link_->isSimulated() ? QStringLiteral("Máquina simulada")
                                                  : QStringLiteral("CNC") + (grbl_ && grbl_->isEmulated() ? QStringLiteral(" (emulador)") : QString()),
                             bg, fg, st,
                             !link_->isSimulated() && sender_->busy()
                                 ? QStringLiteral(" <span style='color:gray'>· GRBL: %1</span>").arg(machineState)
                                 : QString()));
    const bool busy = sender_->busy();
    const bool pending = pendingFile_ >= 0 && !busy;
    btnSend_->setEnabled(!busy && sender_->fileCount() > 0);
    btnSend_->setText(pending ? QStringLiteral("Reanudar (archivo %1)").arg(pendingFile_ + 1) : QStringLiteral("Enviar…"));
    btnSend_->setToolTip(pending ? QStringLiteral("Vuelve a la ventana de la pausa entre archivos, donde se dejó.")
                                 : QStringLiteral("Abre el diálogo «Enviar a la CNC»: correcciones, avisos y comprobaciones."));
    btnPause_->setEnabled(busy);
    btnPause_->setText(sender_->state() == JobSender::State::Paused ? QStringLiteral("Reanudar") : QStringLiteral("Pausa"));
    btnStop_->setEnabled(busy || pending);
    fileCombo_->setEnabled(!busy);
}

// ---------------------------------------------------------------------------
// Correcciones
// ---------------------------------------------------------------------------
QWidget *CncPage::buildCorrections()
{
    auto *w = new QWidget;
    auto *v = new QVBoxLayout(w);
    v->addWidget(label(QStringLiteral(
        "Se aplican al G-code al <b>cargar el trabajo</b> y al <b>exportarlo</b>. Solo se aplica lo que está medido "
        "en la cara de cada archivo.")));
    heightMap_ = new QCheckBox(QStringLiteral("Aplicar el mapa de alturas (corrige la Z punto a punto)"));
    heightMap_->setObjectName(QStringLiteral("activarMapa"));
    v->addWidget(heightMap_);
    hmState_ = label(QString());
    hmState_->setContentsMargins(22, 0, 0, 6);
    v->addWidget(hmState_);
    v->addWidget(label(QStringLiteral("<b>Alineación con la placa real</b> (giro y desplazamiento en X Y):")));
    none_ = new QRadioButton(QStringLiteral("Sin alineación (el G-code tal cual)"));
    fid_ = new QRadioButton(QStringLiteral("Por agujeros fiduciales"));
    edges_ = new QRadioButton(QStringLiteral("Por los bordes de la placa"));
    none_->setObjectName(QStringLiteral("alinNinguna"));
    fid_->setObjectName(QStringLiteral("alinFiduciales"));
    edges_->setObjectName(QStringLiteral("alinBordes"));
    auto *grp = new QButtonGroup(this);
    for (auto *r : {none_, fid_, edges_}) {
        grp->addButton(r);
        v->addWidget(r);
    }
    share_ = new QCheckBox(QStringLiteral("La misma alineación en las dos caras (sujeción con ejes fijos)"));
    share_->setObjectName(QStringLiteral("alineacionCompartida"));
    share_->setToolTip(QStringLiteral("La placa se fija con ejes en agujeros simétricos de las esquinas: al voltearla queda con "
                                      "el mismo giro y desplazamiento. La cara sin medir usa lo medido en la otra."));
    v->addWidget(share_);
    alignState_ = label(QString());
    alignState_->setContentsMargins(22, 0, 0, 6);
    v->addWidget(alignState_);
    auto *fl = new QFormLayout;
    segment_ = new QDoubleSpinBox;
    segment_->setRange(0.2, 10);
    segment_->setDecimals(1);
    segment_->setSuffix(QStringLiteral(" mm"));
    segment_->setValue(1.0);
    segment_->setToolTip(QStringLiteral("Con el mapa de alturas, los tramos de corte se dividen para seguir la superficie"));
    fl->addRow(QStringLiteral("Tramos de corte de como mucho:"), segment_);
    v->addLayout(fl);
    v->addWidget(label(QStringLiteral("<b>Avisos</b>")));
    notices_ = new QListWidget;
    notices_->setObjectName(QStringLiteral("avisosCnc"));
    notices_->setWordWrap(true);
    v->addWidget(notices_, 1);
    auto *exp = new QPushButton(QStringLiteral("Exportar G-code con correcciones…"));
    exp->setObjectName(QStringLiteral("exportarCorregido"));
    connect(exp, &QPushButton::clicked, this, &CncPage::exportRequested);
    v->addWidget(exp);

    connect(heightMap_, &QCheckBox::toggled, this, [this](bool on) {
        if (updating_)
            return;
        storeCorrections();
        // El trabajo del proyecto ya cargado se vuelve a generar: lo marcado es lo que se envía.
        // Si no se puede (G-code que el corrector no admite…), la casilla vuelve a como estaba
        if (projectJob_ && !sender_->busy() && sender_->fileCount() > 0 && !loadProjectJob()) {
            updating_ = true;
            heightMap_->setChecked(!on);
            updating_ = false;
            storeCorrections();
            return;
        }
        if (on) {
            for (const auto &n : currentNotices())
                if (n.title.find("Mapa de alturas sin calcular") != std::string::npos
                    || n.title.find("Mapa de alturas no válido") != std::string::npos) {
                    popup::warning(this, QString::fromStdString(n.title), QString::fromStdString(n.text));
                    break;
                }
        } else {
            // Advertencia crítica: «Cancelar» lo deja activado
            for (const auto &n : currentNotices())
                if (n.level == calib::NoticeLevel::Critical
                    && !popup::critical(this, QString::fromStdString(n.title),
                                        QString::fromStdString(n.text) + QStringLiteral("\n\n¿Desactivarlo de todos modos?"))) {
                    heightMap_->setChecked(true);
                    break;
                }
        }
    });
    connect(grp, &QButtonGroup::buttonToggled, this, [this](QAbstractButton *, bool checked) {
        if (!updating_ && checked)
            storeCorrections();
    });
    connect(segment_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!updating_)
            storeCorrections();
    });
    connect(share_, &QCheckBox::toggled, this, [this] {
        if (!updating_)
            storeCorrections();
    });
    connect(model_, &ProjectModel::calibrationChanged, this, &CncPage::refreshCorrections);
    connect(model_, &ProjectModel::operationsChanged, this, &CncPage::refreshCorrections);
    connect(model_, &ProjectModel::boardChanged, this, &CncPage::refreshCorrections);
    refreshCorrections();
    return w;
}

void CncPage::setHeightMapEnabled(bool on)
{
    heightMap_->setChecked(on);
}

void CncPage::setAlignMethod(calib::AlignMethod m)
{
    (m == calib::AlignMethod::Fiducials ? fid_ : m == calib::AlignMethod::Edges ? edges_ : none_)->setChecked(true);
}

void CncPage::storeCorrections()
{
    calib::CorrectionSettings s;
    s.heightMap = heightMap_->isChecked();
    s.align = fid_->isChecked() ? calib::AlignMethod::Fiducials : edges_->isChecked() ? calib::AlignMethod::Edges : calib::AlignMethod::None;
    s.segmentLength = segment_->value();
    s.shareAlignment = share_->isChecked();
    updating_ = true;
    model_->setCorrectionSettings(s);
    updating_ = false;
    refreshCorrections();
}

std::vector<calib::Notice> CncPage::currentNotices() const
{
    std::set<MachiningSide> sides;
    for (const auto &op : model_->operations())
        if (op.spec.enabled && !op.spec.isPause())
            sides.insert(op.spec.side);
    std::vector<calib::JobArea> jobs;
    for (auto s : sides) {
        calib::JobArea a;
        a.side = s;
        jobs.push_back(a);
    }
    return calib::correctionNotices(model_->calibration(), jobs);
}

void CncPage::refreshCorrections()
{
    if (updating_)
        return;
    updating_ = true;
    const auto &c = model_->calibration();
    heightMap_->setChecked(c.settings.heightMap);
    setAlignMethod(c.settings.align);
    segment_->setValue(c.settings.segmentLength);
    share_->setChecked(c.settings.shareAlignment);
    QStringList hm, al;
    for (auto s : {MachiningSide::Top, MachiningSide::Bottom}) {
        const auto &sc = c.side(s);
        std::string why;
        if (sc.heightMap.measured() && !sc.heightMap.usable(&why, c.allowSimulatedMaps))
            hm << QStringLiteral("cara %1: <span style='color:#B3261E'>mapa no válido, no se aplica (%2)</span>")
                      .arg(QString::fromUtf8(sideName(s)), QString::fromStdString(why).toHtmlEscaped());
        else
        hm << (sc.heightMap.measured()
                   ? QStringLiteral("cara %1: medido %2 (%3×%4, desnivel %5 mm)")
                         .arg(QString::fromUtf8(sideName(s)), QString::fromStdString(sc.heightMapDate))
                         .arg(sc.heightMap.nx)
                         .arg(sc.heightMap.ny)
                         .arg(num(sc.heightMap.maxZ() - sc.heightMap.minZ()))
                   : QStringLiteral("cara %1: sin medir").arg(QString::fromUtf8(sideName(s))));
        const QString fs = sc.fiducialFit.ok ? QStringLiteral("fiduciales %1° (error máx. %2 mm)")
                                                   .arg(num(sc.fiducialFit.t.angleDeg(), 3), num(sc.fiducialFit.maxResidual))
                                             : QStringLiteral("fiduciales sin medir");
        const QString es = sc.edges.measured ? QStringLiteral("bordes %1°").arg(num(sc.edges.angleDeg, 3)) : QStringLiteral("bordes sin medir");
        bool shared = false;
        calib::alignmentFor(c, s, &shared);
        al << QStringLiteral("cara %1: %2; %3%4")
                  .arg(QString::fromUtf8(sideName(s)), fs, es,
                       shared ? QStringLiteral(" → <b>usa la alineación de la otra cara</b>") : QString());
    }
    hmState_->setText(QStringLiteral("<span style='color:gray'>%1</span>").arg(hm.join(QStringLiteral("<br>"))));
    alignState_->setText(QStringLiteral("<span style='color:gray'>%1</span>").arg(al.join(QStringLiteral("<br>"))));
    if (correctionsMini_) {
        const QString method = c.settings.align == calib::AlignMethod::Fiducials ? QStringLiteral("fiduciales")
                               : c.settings.align == calib::AlignMethod::Edges   ? QStringLiteral("bordes")
                                                                                 : QStringLiteral("ninguna");
        correctionsMini_->setText(QStringLiteral("Mapa de alturas: <b>%1</b><br>Alineación: <b>%2</b>")
                                      .arg(!c.settings.heightMap ? QStringLiteral("desactivado")
                                           : (c.side(MachiningSide::Top).heightMap.usable(nullptr, c.allowSimulatedMaps)
                                              || c.side(MachiningSide::Bottom).heightMap.usable(nullptr, c.allowSimulatedMaps))
                                               ? QStringLiteral("activo")
                                               : QStringLiteral("activo, <span style='color:#B3261E'>sin mapa válido: no se aplica</span>"),
                                           method));
    }
    notices_->clear();
    for (const auto &n : currentNotices()) {
        const QString level = n.level == calib::NoticeLevel::Critical ? QStringLiteral("CRÍTICO")
                              : n.level == calib::NoticeLevel::Warning ? QStringLiteral("Aviso")
                                                                       : QStringLiteral("Información");
        auto *it = new QListWidgetItem(
            QStringLiteral("%1: %2\n%3").arg(level, QString::fromStdString(n.title), QString::fromStdString(n.text)));
        if (n.level == calib::NoticeLevel::Critical)
            it->setForeground(QColor(192, 57, 43));
        else if (n.level == calib::NoticeLevel::Warning)
            it->setForeground(QColor(166, 106, 0));
        notices_->addItem(it);
    }
    updating_ = false;
}

} // namespace adza::app
