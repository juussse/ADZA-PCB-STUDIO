// SPDX-License-Identifier: MIT
#include "CncPage.h"

#include "CalibrationPage.h"
#include "Controls.h"
#include "SendJobDialog.h"
#include "Theme.h"
#include "Icons.h"
#include "SafetyDialogs.h"
#include "SimulationView.h"
#include "ToolChangeDialog.h"
#include "machine/GrblCommands.h"
#include "services/GcodeExport.h"
#include "services/JobSender.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QButtonGroup>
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
    link_ = new SimulatedMachineLink(this);
    sender_ = new JobSender(this);
    sender_->setLink(link_);
    calib_ = new CalibrationPage(model_, machineFn_, link_);

    auto *split = new QSplitter(Qt::Horizontal);
    auto *root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 4, 4);
    root->addWidget(split);
    split->addWidget(buildMachines());

    // --- Izquierda: visualizador y programa ---------------------------------
    auto *leftSplit = new QSplitter(Qt::Vertical);
    {
        auto *w = new QWidget;
        auto *v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        auto *bar = new QHBoxLayout;
        viewMode_ = new QComboBox;
        viewMode_->setObjectName(QStringLiteral("vistaCnc"));
        viewMode_->addItems({QStringLiteral("Planta"), QStringLiteral("3D")});
        follow_ = new QCheckBox(QStringLiteral("Seguir la herramienta"));
        zoomTool_ = new QCheckBox(QStringLiteral("Ampliar en la herramienta"));
        zoomTool_->setObjectName(QStringLiteral("ampliarHerramienta"));
        zoomTool_->setToolTip(QStringLiteral("Planta de 12 mm centrada en la herramienta: para alinear a ojo"));
        auto *fit = new QPushButton(icons::icon(QStringLiteral("fit")), QString());
        fit->setToolTip(QStringLiteral("Ajustar a la vista"));
        bar->addWidget(new QLabel(QStringLiteral("Vista:")));
        bar->addWidget(viewMode_);
        bar->addWidget(follow_);
        bar->addWidget(zoomTool_);
        bar->addStretch();
        bar->addWidget(fit);
        v->addLayout(bar);
        view_ = new SimulationView;
        view_->setObjectName(QStringLiteral("visualizadorCnc"));
        view_->setLive(true);
        view_->setShowPaths(true);
        view_->setOverlay([this](QPainter &p, const SimulationView::MapFn &map, double ppm, bool threeD) {
            calib_->paintOverlay(p, map, ppm, threeD);
        });
        v->addWidget(view_, 1);
        leftSplit->addWidget(w);
        connect(viewMode_, &QComboBox::currentIndexChanged, this, [this](int i) {
            view_->setMode(i == 0 ? SimulationView::Mode::Plan : SimulationView::Mode::ThreeD);
        });
        connect(follow_, &QCheckBox::toggled, this, [this](bool on) {
            view_->setCameraMode(on ? SimulationView::CameraMode::FollowTool : SimulationView::CameraMode::Standard);
        });
        connect(zoomTool_, &QCheckBox::toggled, this, [this](bool on) {
            if (on && viewMode_->currentIndex() != 0)
                viewMode_->setCurrentIndex(0);
            view_->setToolZoom(on ? std::max(20.0, view_->height() / 12.0) : 0.0);
        });
        connect(fit, &QPushButton::clicked, view_, &SimulationView::fit);
    }
    {
        auto *g = new QGroupBox(QStringLiteral("Programa"));
        auto *v = new QVBoxLayout(g);
        auto *top = new QHBoxLayout;
        programInfo_ = new QLabel(QStringLiteral("Sin programa cargado."));
        fileCombo_ = new QComboBox;
        fileCombo_->setObjectName(QStringLiteral("archivoCnc"));
        fileCombo_->setMinimumWidth(260);
        top->addWidget(programInfo_, 1);
        top->addWidget(fileCombo_);
        v->addLayout(top);
        table_ = new SenderTableModel(sender_, this);
        program_ = new QTableView;
        program_->setObjectName(QStringLiteral("programaCnc"));
        program_->setModel(table_);
        program_->verticalHeader()->setVisible(false);
        program_->verticalHeader()->setDefaultSectionSize(20);
        program_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
        program_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
        program_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
        program_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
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
        speed_->setToolTip(QStringLiteral("Velocidad del ensayo con la máquina simulada"));
        theme::markExpert(bOpen);
        row->addWidget(bLoad);
        row->addWidget(bOpen);
        row->addSpacing(16);
        row->addWidget(btnSend_);
        row->addWidget(btnPause_);
        row->addWidget(btnStop_);
        row->addStretch();
        row->addWidget(new QLabel(QStringLiteral("Simulación:")));
        row->addWidget(speed_);
        v->addLayout(row);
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
        v->addWidget(bar_);
        v->addLayout(prow);
        leftSplit->addWidget(g);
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
        connect(speed_, &QComboBox::currentIndexChanged, this, [this] { sender_->setSpeed(speed_->currentData().toDouble()); });
        connect(fileCombo_, &QComboBox::currentIndexChanged, this, [this](int i) {
            if (updating_ || i < 0)
                return;
            sender_->showFile(i);
            pushJobToView();
        });
    }
    leftSplit->setStretchFactor(0, 3);
    leftSplit->setStretchFactor(1, 2);
    split->addWidget(leftSplit);

    // --- Derecha: estado, control y pestañas -----------------------------------
    auto *rightW = new QWidget;
    auto *right = new QVBoxLayout(rightW);
    right->setContentsMargins(0, 0, 0, 0);
    {
        auto *g = new QGroupBox(QStringLiteral("Estado"));
        auto *v = new QVBoxLayout(g);
        state_ = new QLabel;
        state_->setObjectName(QStringLiteral("estadoCnc"));
        state_->setTextFormat(Qt::RichText);
        v->addWidget(state_);
        auto *tiles = new QHBoxLayout;
        tiles->setSpacing(6);
        QFont big(QStringLiteral("monospace"));
        big.setStyleHint(QFont::Monospace);
        big.setPointSizeF(12.5);
        big.setBold(true);
        const char *axes[] = {"X trabajo", "Y trabajo", "Z trabajo"};
        for (int i = 0; i < 3; ++i) {
            auto *f = new QFrame;
            f->setObjectName(QStringLiteral("tarjetaEje"));
            auto *fv = new QVBoxLayout(f);
            fv->setContentsMargins(10, 6, 10, 6);
            fv->setSpacing(0);
            auto *cap = new QLabel(QString::fromUtf8(axes[i]));
            cap->setObjectName(QStringLiteral("tituloTarjeta"));
            tile_[i] = new QLabel(QStringLiteral("0,000"));
            tile_[i]->setFont(big);
            fv->addWidget(cap);
            fv->addWidget(tile_[i]);
            tiles->addWidget(f, 1);
        }
        v->addLayout(tiles);
        work_ = new QLabel;
        work_->setVisible(false);   // texto completo (pruebas y lectores de pantalla)
        v->addWidget(work_);
        machinePos_ = new QLabel;
        machinePos_->setWordWrap(true);
        machinePos_->setObjectName(QStringLiteral("textoSecundario"));
        theme::markExpert(machinePos_);
        v->addWidget(machinePos_);
        right->addWidget(g);
    }
    {
        auto *g = new QGroupBox(QStringLiteral("Mover"));
        auto *v = new QVBoxLayout(g);
        auto *h = new QHBoxLayout;
        auto *pad = new JogPad;
        connect(pad, &JogPad::jog, this, [this](int dx, int dy) {
            const double st = step_->value();
            calib_->jog(dx * st, dy * st, 0);
        });
        connect(pad, &JogPad::home, this, [this] { calib_->goTo(0, 0); });
        h->addWidget(pad);
        auto *zc = new QVBoxLayout;
        zc->addStretch();
        for (int dz : {1, -1}) {
            auto *b = new QPushButton(dz > 0 ? QStringLiteral("Z+") : QStringLiteral("Z−"));
            b->setObjectName(dz > 0 ? QStringLiteral("moverZmas") : QStringLiteral("moverZmenos"));
            b->setFixedSize(64, 44);
            connect(b, &QPushButton::clicked, this, [this, dz] { calib_->jog(0, 0, dz * step_->value()); });
            zc->addWidget(b);
        }
        zc->addStretch();
        h->addLayout(zc);
        auto *col = new QVBoxLayout;
        col->setSpacing(4);
        auto add = [&](const QString &t, auto fn, bool expert = false) {
            auto *b = new QPushButton(t);
            connect(b, &QPushButton::clicked, this, fn);
            if (expert)
                theme::markExpert(b);
            col->addWidget(b);
        };
        // Cero de trabajo por eje (G10 L20 P1) en la posición actual
        auto *zeroLabel = new QLabel(QStringLiteral("CERO DE TRABAJO AQUÍ"));
        zeroLabel->setObjectName(QStringLiteral("tituloTarjeta"));
        col->addWidget(zeroLabel);
        auto *zg = new QGridLayout;
        zg->setSpacing(4);
        const struct {
            const char *text, *name, *tip;
            bool x, y, z;
        } zeros[] = {
            {"X0", "ceroX", "Fija X = 0 en la posición actual (G10 L20 P1 X0)", true, false, false},
            {"Y0", "ceroY", "Fija Y = 0 en la posición actual (G10 L20 P1 Y0)", false, true, false},
            {"XY0", "ceroXY", "Fija X = 0 e Y = 0 en la posición actual (G10 L20 P1 X0 Y0)", true, true, false},
            {"Z0", "ceroZ", "Fija Z = 0 en la posición actual, a mano (G10 L20 P1 Z0).\n"
                            "Para medirlo con la sonda use «Z con sonda».", false, false, true},
        };
        int zi = 0;
        for (const auto &zr : zeros) {
            auto *b = new QPushButton(QString::fromLatin1(zr.text));
            b->setObjectName(QString::fromLatin1(zr.name));
            b->setToolTip(QString::fromUtf8(zr.tip));
            b->setMinimumWidth(52);
            const bool x = zr.x, y = zr.y, z = zr.z;
            connect(b, &QPushButton::clicked, this, [this, x, y, z] { setWorkZero(x, y, z); });
            zg->addWidget(b, zi / 2, zi % 2);
            ++zi;
        }
        col->addLayout(zg);
        add(QStringLiteral("Z con sonda"), [this] { calib_->zeroZWithContinuity(); });
        add(QStringLiteral("Desbloquear ($X)"), [this] { sendConsole(QStringLiteral("$X")); });
        add(QStringLiteral("Montar la sonda"), [this] { calib_->mountSelectedProbe(); }, true);
        add(QStringLiteral("Montar la herramienta"), [this] { calib_->mountTool(); }, true);
        col->addStretch();
        h->addLayout(col, 1);
        v->addLayout(h);
        auto *steps = new QHBoxLayout;
        steps->setSpacing(4);
        steps->addWidget(new QLabel(QStringLiteral("Paso:")));
        step_ = new QDoubleSpinBox;
        step_->setRange(0.01, 50);
        step_->setValue(1.0);
        step_->setSuffix(QStringLiteral(" mm"));
        step_->setObjectName(QStringLiteral("pasoMover"));
        auto *grp = new QButtonGroup(g);
        for (double st : {0.01, 0.1, 1.0, 10.0}) {
            auto *b = new QPushButton(QString::number(st).replace(QLatin1Char('.'), QLatin1Char(',')));
            b->setCheckable(true);
            b->setChecked(st == 1.0);
            b->setFixedWidth(52);
            grp->addButton(b);
            steps->addWidget(b);
            connect(b, &QPushButton::clicked, this, [this, st] { step_->setValue(st); });
        }
        connect(step_, &QDoubleSpinBox::valueChanged, this, [grp](double val) {
            for (auto *b : grp->buttons())
                if (std::abs(b->text().replace(QLatin1Char(','), QLatin1Char('.')).toDouble() - val) < 1e-9)
                    b->setChecked(true);
        });
        steps->addWidget(step_);
        theme::markExpert(step_);
        steps->addStretch();
        v->addLayout(steps);
        right->addWidget(g);
    }
    auto *tabs = new QTabWidget;
    panelTabs_ = tabs;
    tabs->setObjectName(QStringLiteral("panelCnc"));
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
    tabs->addTab(buildCorrections(), QStringLiteral("Correcciones"));
    // Estado y Mover arriba, pestañas abajo: el divisor deja más sitio a la calibración
    auto *rightSplit = new QSplitter(Qt::Vertical);
    rightSplit->addWidget(rightW);
    rightSplit->addWidget(tabs);
    rightSplit->setStretchFactor(0, 0);
    rightSplit->setStretchFactor(1, 1);
    rightSplit->setMinimumWidth(440);
    rightSplit->setMaximumWidth(660);
    split->addWidget(rightSplit);
    split->setStretchFactor(1, 3);
    split->setStretchFactor(2, 2);
    split->setCollapsible(1, false);
    split->setSizes({250, 900, 560});

    // --- Conexiones ------------------------------------------------------------
    connect(link_, &MachineLink::positionChanged, this, &CncPage::updateLive);
    connect(link_, &MachineLink::response, this, [this](const QString &line, const QString &reply, bool ok) {
        if (sender_->busy() && !consoleProgram_->isChecked() && ok)
            return;
        appendConsole(QStringLiteral("> %1\n< %2").arg(line, reply));
    });
    connect(sender_, &JobSender::progress, this, &CncPage::updateLive);
    connect(sender_, &JobSender::stateChanged, this, &CncPage::updateState);
    connect(sender_, &JobSender::fileFinished, this, &CncPage::onFileFinished);
    connect(sender_, &JobSender::stopped, this, [this](const QString &why) {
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
    connect(calib_, &CalibrationPage::zoomToToolRequested, zoomTool_, &QCheckBox::setChecked);
    connect(calib_, &CalibrationPage::reviewRequested, this, [this] { panelTabs_->setCurrentIndex(2); });
    connect(model_, &ProjectModel::boardChanged, this, &CncPage::pushJobToView);
    sender_->setSpeed(speed_->currentData().toDouble());
    pushJobToView();
    updateState();
    updateLive();
}

// ---------------------------------------------------------------------------
// Envío
// ---------------------------------------------------------------------------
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
    w->setMinimumWidth(230);
    w->setMaximumWidth(300);
    auto *v = new QVBoxLayout(w);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(8);
    auto *title = new QLabel(QStringLiteral("MÁQUINAS"));
    title->setObjectName(QStringLiteral("tituloTarjeta"));
    v->addWidget(title);
    auto card = [v](const QString &name, const QString &obj) {
        auto *f = new QFrame;
        f->setObjectName(QStringLiteral("tarjetaMaquina"));
        f->setProperty("activa", false);
        auto *fl = new QHBoxLayout(f);
        fl->setContentsMargins(10, 8, 10, 8);
        auto *ic = new QLabel;
        ic->setPixmap(icons::pixmap(QStringLiteral("machine"), 22));
        auto *txt = new QLabel;
        txt->setObjectName(obj);
        txt->setTextFormat(Qt::RichText);
        txt->setWordWrap(true);
        txt->setText(name);
        fl->addWidget(ic, 0, Qt::AlignTop);
        fl->addWidget(txt, 1);
        v->addWidget(f);
        return f;
    };
    auto *sim = card(QString(), QStringLiteral("maquinaSimulada"));
    sim->setProperty("activa", true);
    auto *real = card(QString(), QStringLiteral("maquinaReal"));
    machineCards_ = {sim, real};
    auto *connectBtn = new QPushButton(icons::icon(QStringLiteral("plug"), Qt::white), QStringLiteral("Conectar"));
    connectBtn->setObjectName(QStringLiteral("conectarMaquina"));
    theme::setRole(connectBtn, theme::Role::Primary);
    connectBtn->setToolTip(QStringLiteral("Conectar con la máquina real por USB (Etapa G)"));
    v->addWidget(connectBtn);
    connect(connectBtn, &QPushButton::clicked, this, [this] {
        popup::info(this, QStringLiteral("Conectar"),
                    QStringLiteral("La conexión con la máquina real por el puerto serie llega en la Etapa G.\n\n"
                                   "Mientras tanto, esta pestaña trabaja con la máquina simulada: puede ensayar la "
                                   "calibración, los ceros de trabajo y el envío completo sin riesgo."));
    });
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
    connect(review, &QPushButton::clicked, this, [this] { panelTabs_->setCurrentIndex(2); });
    v->addWidget(review);
    v->addStretch(1);
    refreshMachines();
    return w;
}

void CncPage::refreshMachines()
{
    if (machineCards_.size() < 2)
        return;
    const auto m = machineFn_();
    if (auto *l = findChild<QLabel *>(QStringLiteral("maquinaSimulada")))
        l->setText(QStringLiteral("<b>Máquina simulada</b><br><span style='color:#1E8449'>Conectada</span>"
                                  " <span style='color:gray'>· ensayo</span>"));
    if (auto *l = findChild<QLabel *>(QStringLiteral("maquinaReal")))
        l->setText(QStringLiteral("<b>%1</b><br><span style='color:gray'>Sin conexión · %2 baudios</span>")
                       .arg(QString::fromStdString(m.name).toHtmlEscaped())
                       .arg(m.baudRate));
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
    const auto &bd = model_->board();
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
        job.push_back(f);
    }
    view_->setDefaultSide(calib_->side());
    view_->setJob(job, sender_->currentFile(), b);
    updateLive();
}

void CncPage::loadFiles(const std::vector<cam::GcodeFile> &files, const QString &source)
{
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
    const auto machine = machineFn_();
    cam::PostResult r = buildGcode(*model_, machine, defaultProgramName(*model_));
    if (!r.ok()) {
        QStringList errs;
        for (const auto &d : r.diagnostics)
            if (d.severity == Severity::Error)
                errs << QString::fromStdString(d.message);
        popup::warning(this, QStringLiteral("Cargar el trabajo"),
                       QStringLiteral("No se puede generar el G-code:\n• %1").arg(errs.join(QStringLiteral("\n• "))));
        return false;
    }
    const int corrected = applyCalibration(r, *model_);
    for (const auto &d : r.diagnostics)
        if (d.severity == Severity::Error) {
            popup::warning(this, QStringLiteral("Cargar el trabajo"), QString::fromStdString(d.message));
            return false;
        }
    projectJob_ = true;
    loadFiles(r.files, corrected ? QStringLiteral("Trabajo del proyecto (con correcciones)")
                                 : QStringLiteral("Trabajo del proyecto (sin correcciones)"));
    appendConsole(QStringLiteral("** Trabajo cargado: %1 archivo(s); %2 con correcciones de calibración.")
                      .arg(r.files.size())
                      .arg(corrected));
    return true;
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
    link_->mountTool();   // máquina simulada: la sonda 3D no corta
    appendConsole(QStringLiteral("** Enviando %1").arg(QString::fromStdString(sender_->file(index).name)));
    return sender_->startFile(index);
}

bool CncPage::openSendDialog()
{
    if (sender_->busy()) {
        popup::info(this, QStringLiteral("Enviar a la CNC"), QStringLiteral("Ya se está enviando un trabajo: páuselo o deténgalo antes."));
        return false;
    }
    if (link_->inAlarm()) {
        popup::warning(this, QStringLiteral("Enviar a la CNC"), QStringLiteral("La máquina está en alarma: desbloquéela ($X) y revise la posición."));
        return false;
    }
    // El trabajo del proyecto se vuelve a generar (correcciones y secuencia al día)
    if (model_->operationCount() > 0 && (projectJob_ || sender_->fileCount() == 0) && !loadProjectJob())
        return false;
    if (sender_->fileCount() == 0) {
        popup::info(this, QStringLiteral("Enviar a la CNC"),
                    QStringLiteral("No hay trabajo: cree operaciones en la pestaña Operaciones o abra un archivo de G-code."));
        return false;
    }
    SendJobDialog::Job job;
    job.source = source_;
    job.files = sender_->files();
    job.project = projectJob_;
    job.machine = QString::fromStdString(machineFn_().name);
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
    sender_->stop();
}

void CncPage::onFileFinished(int index)
{
    if (index + 1 >= sender_->fileCount()) {
        appendConsole(QStringLiteral("** Trabajo terminado."));
        popup::info(this, QStringLiteral("Trabajo terminado"),
                    QStringLiteral("Se enviaron los %1 archivo(s). Apague el husillo, aspire el polvo y retire la placa con "
                                   "cuidado.")
                        .arg(sender_->fileCount()));
        return;
    }
    const auto &nf = sender_->file(index + 1);
    if (nf.toolChange)
        link_->simulateToolChange(((index + 1) % 2) ? 1.37 : -0.84);   // otra longitud de herramienta
    ToolChangeDialog dlg(nf, machineFn_(), link_, this);
    bool go;
    if (popup::automaticAnswers())
        go = toolChangeHandler_ ? toolChangeHandler_(dlg) : dlg.tryContinue();
    else
        go = dlg.exec() == QDialog::Accepted;
    if (!go) {
        appendConsole(QStringLiteral("** Trabajo detenido antes del archivo %1 de %2.").arg(index + 2).arg(sender_->fileCount()));
        return;
    }
    updating_ = true;
    fileCombo_->setCurrentIndex(index + 1);
    updating_ = false;
    if (!confirmFile(index + 1))
        return;
    appendConsole(QStringLiteral("** Enviando %1").arg(QString::fromStdString(nf.name)));
    sender_->startFile(index + 1);
    pushJobToView();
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
        on = link_->cnc().spindleOn();
    }
    view_->setLivePosition(pos, done, on);
    const QVector3D w = link_->workPosition(), o = link_->workOffset();
    work_->setText(QStringLiteral("X %1   Y %2   Z %3").arg(num(pos.x), num(pos.y), num(pos.z)));
    tile_[0]->setText(num(pos.x));
    tile_[1]->setText(num(pos.y));
    tile_[2]->setText(num(pos.z));
    machinePos_->setText(QStringLiteral("Máquina: X %1  Y %2  Z %3 · origen G54: X %4 Y %5 Z %6")
                             .arg(num(w.x() + o.x()), num(w.y() + o.y()), num(w.z() + o.z()))
                             .arg(num(o.x()), num(o.y()), num(o.z())));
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

void CncPage::updateState()
{
    refreshMachines();
    QString st;
    switch (sender_->state()) {
    case JobSender::State::Idle: st = QStringLiteral("En reposo"); break;
    case JobSender::State::Running: st = QStringLiteral("Enviando"); break;
    case JobSender::State::Paused: st = QStringLiteral("En pausa"); break;
    case JobSender::State::FileDone: st = QStringLiteral("Archivo terminado: cambio de herramienta"); break;
    case JobSender::State::Finished: st = QStringLiteral("Trabajo terminado"); break;
    case JobSender::State::Stopped: st = QStringLiteral("Detenido"); break;
    case JobSender::State::Error: st = QStringLiteral("Error"); break;
    }
    QString bg = QStringLiteral("#E1E9F6"), fg = QStringLiteral("#1F3864");
    switch (sender_->state()) {
    case JobSender::State::Running: bg = QStringLiteral("#DDF3E8"); fg = QStringLiteral("#1D6B45"); break;
    case JobSender::State::Paused:
    case JobSender::State::FileDone: bg = QStringLiteral("#FFF1D6"); fg = QStringLiteral("#8A5A00"); break;
    case JobSender::State::Error: bg = QStringLiteral("#FBE0DD"); fg = QStringLiteral("#B3261E"); break;
    default: break;
    }
    if (link_->inAlarm()) {
        st = QStringLiteral("ALARMA: desbloquee con $X");
        bg = QStringLiteral("#FBE0DD");
        fg = QStringLiteral("#B3261E");
    }
    state_->setText(QStringLiteral("<b>%1</b> &nbsp; <span style='background:%2; color:%3; font-weight:700'>&nbsp;%4&nbsp;</span>")
                        .arg(link_->isSimulated() ? QStringLiteral("Máquina simulada") : link_->name(), bg, fg, st));
    const bool busy = sender_->busy();
    btnSend_->setEnabled(!busy && sender_->fileCount() > 0);
    btnPause_->setEnabled(busy);
    btnPause_->setText(sender_->state() == JobSender::State::Paused ? QStringLiteral("Reanudar") : QStringLiteral("Pausa"));
    btnStop_->setEnabled(busy);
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
        if (on) {
            for (const auto &n : currentNotices())
                if (n.title.find("Mapa de alturas sin calcular") != std::string::npos) {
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
                                      .arg(c.settings.heightMap ? QStringLiteral("activo") : QStringLiteral("desactivado"),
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
