// SPDX-License-Identifier: MIT
#include "ToolChangeDialog.h"

#include "SafetyDialogs.h"
#include "machine/GrblCommands.h"
#include "services/MachineLink.h"

#include <QCheckBox>
#include <QComboBox>
#include <QTimer>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QTabWidget>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

namespace {
const machine::ProbeConfig *continuityProbe(const machine::MachineProfile &m)
{
    const auto *a = m.activeProbeConfig();
    if (a && a->enabled && a->type == machine::ProbeType::Continuity)
        return a;
    for (const auto &p : m.probes)
        if (p.enabled && p.type == machine::ProbeType::Continuity)
            return &p;
    return nullptr;
}
} // namespace

ToolChangeDialog::ToolChangeDialog(const cam::GcodeFile &next, const machine::MachineProfile &machine, MachineLink *link,
                                   QWidget *parent)
    : QDialog(parent), next_(next), machine_(machine), link_(link)
{
    setWindowTitle(QStringLiteral("Pausa: archivo %1 de %2").arg(next.index + 1).arg(next.count));
    setModal(true);
    resize(760, 720);
    // El contenido va en una zona desplazable (con el láser hay más pasos); los botones, siempre visibles
    auto *outer = new QVBoxLayout(this);
    auto *scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *body = new QWidget;
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);
    auto *v = new QVBoxLayout(body);

    QString what = QString::fromStdString(next.beforeRunning).toHtmlEscaped();
    if (what.isEmpty())
        what = QStringLiteral("Pausa antes de continuar.");
    auto *head = new QLabel(
        QStringLiteral("<h3>%1</h3><p style='font-size:11pt'>%2</p>"
                       "<p>Siguiente: <b>%3</b> — %4<br>Herramienta: <b>%5</b></p>")
            .arg(next.toolChange ? QStringLiteral("Cambio de herramienta")
                 : next.sideChange ? QStringLiteral("Voltear la placa")
                                   : QString::fromStdString(next.pauseTitle).toHtmlEscaped(),
                 what, QString::fromStdString(next.name).toHtmlEscaped(),
                 QString::fromStdString(next.title).toHtmlEscaped(),
                 QString::fromStdString(next.firstTool).toHtmlEscaped()));
    head->setWordWrap(true);
    v->addWidget(head);

    const bool connected = link_ && link_->isConnected();
    status_ = new QLabel;
    status_->setWordWrap(true);
    status_->setTextFormat(Qt::RichText);
    if (!connected)
        status_->setText(QStringLiteral("<span style='color:#b9770e'><b>Sin conexión con la CNC</b>: conéctela en "
                                        "Dispositivo o haga el cambio y el cero Z con su programa de envío y pulse "
                                        "«Continuar» cuando esté listo.</span>"));
    else if (link_->isSimulated())
        status_->setText(QStringLiteral("<span style='color:#1f6fb2'><b>Máquina simulada</b>: los botones funcionan igual "
                                        "que con la CNC real, pero nada se mueve.</span>"));
    else
        status_->setText(QStringLiteral("<span style='color:#c0392b'><b>Máquina real</b> (%1): los botones mueven la CNC. "
                                        "Tenga a mano el botón de parada.</span>")
                             .arg(link_->name().toHtmlEscaped()));
    v->addWidget(status_);

    // --- 1. Mover -------------------------------------------------------------
    auto *gMove = new QGroupBox(QStringLiteral("1. Mover la máquina"));
    auto *ml = new QHBoxLayout(gMove);
    auto *pad = new QGridLayout;
    struct B { const char *t; int r, c; double x, y, z; };
    for (const B &b : {B{"Y+", 0, 1, 0, 1, 0}, B{"X−", 1, 0, -1, 0, 0}, B{"X+", 1, 2, 1, 0, 0}, B{"Y−", 2, 1, 0, -1, 0},
                       B{"Z+", 0, 4, 0, 0, 1}, B{"Z−", 2, 4, 0, 0, -1}}) {
        auto *btn = new QPushButton(QString::fromUtf8(b.t));
        btn->setFixedSize(52, 40);
        btn->setObjectName(QStringLiteral("jog_%1").arg(QString::fromUtf8(b.t)));
        const double x = b.x, y = b.y, z = b.z;
        connect(btn, &QPushButton::clicked, this, [this, x, y, z] {
            const double s = jogStep();
            jog(x * s, y * s, z * s);
        });
        pad->addWidget(btn, b.r, b.c);
        machineButtons_ << btn;
    }
    pad->setColumnMinimumWidth(3, 16);
    ml->addLayout(pad);
    auto *mf = new QFormLayout;
    step_ = new QComboBox;
    for (double s : {0.01, 0.05, 0.1, 0.5, 1.0, 10.0})
        step_->addItem(QStringLiteral("%1 mm").arg(s), s);
    step_->setCurrentIndex(4);
    feed_ = new QDoubleSpinBox;
    feed_->setRange(10, machine.maxFeedXY);
    feed_->setValue(std::min(500.0, machine.maxFeedXY));
    feed_->setSuffix(QStringLiteral(" mm/min"));
    mf->addRow(QStringLiteral("Paso:"), step_);
    mf->addRow(QStringLiteral("Avance:"), feed_);
    auto *up = new QPushButton(QStringLiteral("Subir a la altura de cambio (Z%1)").arg(machine.toolChangeZ));
    connect(up, &QPushButton::clicked, this, &ToolChangeDialog::raiseToToolChange);
    machineButtons_ << up;
    mf->addRow(up);
    // Punto de referencia: allí se fija el cero Z (el del mapa de alturas)
    refBtn_ = new QPushButton(QStringLiteral("Volver al punto de referencia"));
    refBtn_->setObjectName(QStringLiteral("volverReferencia"));
    refBtn_->setToolTip(QStringLiteral("Si se movió la herramienta hacia los lados, vuelve al punto donde se fija el cero Z "
                                       "(sube antes a la altura segura si está más abajo)."));
    refBtn_->setEnabled(false);
    connect(refBtn_, &QPushButton::clicked, this, [this] {
        if (!goToReference() && link_ && link_->isConnected() && !lastOk_)
            popup::warning(this, QStringLiteral("Punto de referencia"), lastReply_);
    });
    machineButtons_ << refBtn_;
    mf->addRow(refBtn_);
    refInfo_ = new QLabel;
    refInfo_->setObjectName(QStringLiteral("infoReferencia"));
    refInfo_->setWordWrap(true);
    refInfo_->setTextFormat(Qt::RichText);
    mf->addRow(refInfo_);
    keys_ = new QCheckBox(QStringLiteral("Mover con el teclado"));
    keys_->setObjectName(QStringLiteral("tecladoCambio"));
    keys_->setToolTip(QStringLiteral("Mantener pulsada una tecla de movimiento mueve la máquina; al soltarla se detiene "
                                     "(las teclas se configuran en Dispositivo)."));
    mf->addRow(keys_);
    pos_ = new QLabel;
    pos_->setObjectName(QStringLiteral("posicionCambio"));
    mf->addRow(QStringLiteral("Posición (trabajo):"), pos_);
    simInfo_ = new QLabel;
    simInfo_->setStyleSheet(QStringLiteral("color:#1f6fb2"));
    mf->addRow(simInfo_);
    ml->addLayout(mf, 1);
    v->addWidget(gMove);

    // --- Láser: alineación (agujero de referencia o bordes marcados con el haz) ------
    laserBox_ = new QGroupBox(QStringLiteral("Alineación del láser"));
    laserBox_->setObjectName(QStringLiteral("origenLaser"));
    auto *ll = new QVBoxLayout(laserBox_);
    pointerBtn_ = new QPushButton(QStringLiteral("Puntero láser"));
    pointerBtn_->setObjectName(QStringLiteral("punteroLaserCambio"));
    pointerBtn_->setCheckable(true);
    pointerBtn_->setVisible(false);
    connect(pointerBtn_, &QPushButton::clicked, this, [this](bool on) {
        if (!setPointer(on))
            pointerBtn_->setChecked(pointerOn_);
    });
    machineButtons_ << pointerBtn_;
    ll->addWidget(pointerBtn_, 0, Qt::AlignLeft);
    laserTabs_ = new QTabWidget;
    laserTabs_->setObjectName(QStringLiteral("metodosLaser"));
    ll->addWidget(laserTabs_);
    // Agujero de referencia
    laserHoleTab_ = new QWidget;
    {
        auto *hl = new QVBoxLayout(laserHoleTab_);
        laserInfo_ = new QLabel;
        laserInfo_->setWordWrap(true);
        laserInfo_->setTextFormat(Qt::RichText);
        hl->addWidget(laserInfo_);
        auto *bLaser = new QPushButton(QStringLiteral("Fijar el origen del láser aquí"));
        bLaser->setObjectName(QStringLiteral("fijarOrigenLaser"));
        bLaser->setToolTip(QStringLiteral("La posición actual pasa a ser la del agujero de referencia (G10 L20 P1 X Y): "
                                          "el G-code del láser queda alineado con lo ya mecanizado."));
        connect(bLaser, &QPushButton::clicked, this, &ToolChangeDialog::assignLaserOrigin);
        machineButtons_ << bLaser;
        hl->addWidget(bLaser);
        hl->addStretch();
    }
    // Bordes inferior e izquierdo, marcados a mano con el haz
    laserEdgeTab_ = new QWidget;
    {
        auto *el = new QVBoxLayout(laserEdgeTab_);
        auto *help = new QLabel(QStringLiteral(
            "Como la medición de bordes, pero con el láser y a mano: mueva el láser (con su puntero o a la potencia "
            "mínima de enfoque) hacia fuera de la placa hasta que el punto <b>deje de estar sobre ella</b> y pulse "
            "«Marcar punto». «Ir al siguiente» acerca la máquina al siguiente punto sugerido. Primero el borde "
            "<b>inferior</b> (hacia Y−) y después el <b>izquierdo</b> (hacia X−). <b>Use gafas de protección.</b>"));
        help->setWordWrap(true);
        help->setTextFormat(Qt::RichText);
        el->addWidget(help);
        auto *row = new QHBoxLayout;
        edgeCount_ = new QComboBox;
        edgeCount_->setObjectName(QStringLiteral("puntosBordeLaser"));
        for (int n : {2, 3, 4})
            edgeCount_->addItem(QStringLiteral("%1 puntos por borde").arg(n), n);
        connect(edgeCount_, &QComboBox::currentIndexChanged, this, [this] { clearLaserEdges(); });
        edgeSpot_ = new QCheckBox;
        edgeSpot_->setObjectName(QStringLiteral("compensarPuntoLaser"));
        edgeSpot_->setChecked(true);
        row->addWidget(edgeCount_);
        row->addWidget(edgeSpot_, 1);
        el->addLayout(row);
        edgeState_ = new QLabel;
        edgeState_->setObjectName(QStringLiteral("estadoBordesLaser"));
        edgeState_->setWordWrap(true);
        edgeState_->setTextFormat(Qt::RichText);
        el->addWidget(edgeState_);
        auto *br = new QHBoxLayout;
        auto *bNext = new QPushButton(QStringLiteral("Ir al siguiente punto"));
        bNext->setObjectName(QStringLiteral("irSiguienteLaser"));
        connect(bNext, &QPushButton::clicked, this, &ToolChangeDialog::goToNextLaserEdgePoint);
        auto *bMark = new QPushButton(QStringLiteral("Marcar punto"));
        bMark->setObjectName(QStringLiteral("marcarPuntoLaser"));
        connect(bMark, &QPushButton::clicked, this, &ToolChangeDialog::markLaserEdgePoint);
        auto *bRedo = new QPushButton(QStringLiteral("Empezar de nuevo"));
        connect(bRedo, &QPushButton::clicked, this, &ToolChangeDialog::clearLaserEdges);
        machineButtons_ << bNext << bMark;
        br->addWidget(bNext);
        br->addWidget(bMark);
        br->addWidget(bRedo);
        el->addLayout(br);
        el->addStretch();
    }
    laserBox_->setVisible(false);
    v->addWidget(laserBox_);

    // --- 2. Fijar el cero Z ------------------------------------------------------
    auto *gZ = new QGroupBox(next.recalibrateZ ? QStringLiteral("2. Volver a fijar el cero Z (obligatorio: herramienta nueva)")
                                               : QStringLiteral("2. Fijar el cero Z (si hace falta)"));
    auto *zl = new QVBoxLayout(gZ);
    zTabs_ = new QTabWidget;
    // Sonda de continuidad
    auto *tp = new QWidget;
    auto *tpl = new QVBoxLayout(tp);
    const auto *probe = continuityProbe(machine);
    auto *pinfo = new QLabel(
        probe ? QStringLiteral("Sonda «%1»: placa de contacto %2 mm, búsqueda hasta %3 mm a %4 mm/min y segunda "
                               "aproximación a %5 mm/min.<br>1) Coloque la herramienta a pocos mm sobre el cobre. "
                               "2) Conecte la pinza a la herramienta y el otro cable al cobre (o ponga la placa de "
                               "contacto). 3) Pulse «Medir Z».")
                    .arg(QString::fromStdString(probe->name).toHtmlEscaped())
                    .arg(probe->plateThickness)
                    .arg(probe->maxTravel)
                    .arg(probe->seekFeed)
                    .arg(probe->latchFeed)
              : QStringLiteral("<span style='color:#c0392b'>El perfil de máquina no tiene una sonda de continuidad "
                               "activa. Añádala en «Máquina → Perfiles» o use el método del papel.</span>"));
    pinfo->setWordWrap(true);
    pinfo->setTextFormat(Qt::RichText);
    tpl->addWidget(pinfo);
    auto *bProbe = new QPushButton(QStringLiteral("Medir Z con la sonda"));
    bProbe->setObjectName(QStringLiteral("medirZSonda"));
    bProbe->setEnabled(probe != nullptr);
    connect(bProbe, &QPushButton::clicked, this, [this] { probeZ(); });
    tpl->addWidget(bProbe);
    tpl->addStretch();
    if (probe)
        machineButtons_ << bProbe;
    zTabs_->addTab(tp, QStringLiteral("Sonda de continuidad"));
    // Papel
    auto *pp = new QWidget;
    auto *ppl = new QVBoxLayout(pp);
    auto *paperInfo = new QLabel(QStringLiteral(
        "1) Ponga una hoja de papel sobre el cobre bajo la herramienta. 2) Baje Z con pasos de 0,1 mm y después de "
        "0,01 mm mientras mueve el papel. 3) Cuando el papel empiece a rozar, pulse «Fijar Z aquí»."));
    paperInfo->setWordWrap(true);
    ppl->addWidget(paperInfo);
    auto *pf = new QFormLayout;
    paper_ = new QDoubleSpinBox;
    paper_->setRange(0, 1);
    paper_->setDecimals(3);
    paper_->setValue(0.1);
    paper_->setSuffix(QStringLiteral(" mm"));
    paper_->setToolTip(QStringLiteral("Espesor del papel (folio normal ≈ 0,1 mm). Z se fija a este valor."));
    pf->addRow(QStringLiteral("Espesor del papel:"), paper_);
    ppl->addLayout(pf);
    auto *fine = new QHBoxLayout;
    for (double s : {-0.1, -0.01, 0.01, 0.1}) {
        auto *b = new QPushButton(QStringLiteral("Z %1%2").arg(s > 0 ? "+" : "").arg(s));
        connect(b, &QPushButton::clicked, this, [this, s] { jog(0, 0, s); });
        fine->addWidget(b);
        machineButtons_ << b;
    }
    ppl->addLayout(fine);
    auto *bPaper = new QPushButton(QStringLiteral("Fijar Z aquí (Z = espesor del papel)"));
    bPaper->setObjectName(QStringLiteral("fijarZPapel"));
    connect(bPaper, &QPushButton::clicked, this, &ToolChangeDialog::setZWithPaper);
    ppl->addWidget(bPaper);
    ppl->addStretch();
    machineButtons_ << bPaper;
    zTabs_->addTab(pp, QStringLiteral("Papel (manual)"));
    zl->addWidget(zTabs_);
    v->addWidget(gZ);

    log_ = new QPlainTextEdit;
    log_->setReadOnly(true);
    log_->setMaximumHeight(90);
    log_->setPlaceholderText(QStringLiteral("Órdenes enviadas a la máquina"));
    v->addWidget(log_);

    auto *bar = new QHBoxLayout;
    auto *stop = new QPushButton(QStringLiteral("Detener el trabajo"));
    auto *later = new QPushButton(QStringLiteral("Cerrar y seguir después"));
    later->setObjectName(QStringLiteral("cerrarSeguirDespues"));
    later->setToolTip(QStringLiteral("Cierra la ventana sin perder lo hecho (también con Esc): el trabajo queda en pausa "
                                     "entre archivos. Para volver, pulse «Reanudar» en Dispositivo."));
    auto *cont = new QPushButton(QStringLiteral("Continuar con el siguiente archivo"));
    cont->setObjectName(QStringLiteral("continuarSiguiente"));
    cont->setDefault(true);
    bar->addWidget(stop);
    bar->addStretch();
    bar->addWidget(later);
    bar->addWidget(cont);
    outer->addLayout(bar);
    connect(later, &QPushButton::clicked, this, &ToolChangeDialog::closeLater);
    connect(stop, &QPushButton::clicked, this, [this] {
        if (popup::question(this, QStringLiteral("Detener el trabajo"),
                            QStringLiteral("¿Detener el trabajo? Los archivos restantes no se ejecutarán."), false, true)) {
            stopped_ = true;
            reject();
        }
    });
    connect(cont, &QPushButton::clicked, this, [this] {
        if (tryContinue())
            accept();
    });

    setProperty("tecladoMovimiento", true);   // la pestaña Dispositivo atiende las teclas aquí
    refInfo_->setText(QStringLiteral("<span style='color:gray'>Sin punto de referencia.</span>"));
    for (auto *b : machineButtons_)
        b->setEnabled(connected && b->isEnabled());
    refBtn_->setProperty("conectado", connected);
    step_->setEnabled(connected);
    feed_->setEnabled(connected);
    if (link_)
        connect(link_, &MachineLink::response, this, [this](const QString &line, const QString &reply, bool ok) {
            lastOk_ = ok;
            lastReply_ = reply;
            log(QStringLiteral("> %1   %2").arg(line, reply));
        });
    refreshPosition();
}

double ToolChangeDialog::jogStep() const
{
    return step_->currentData().toDouble();
}

void ToolChangeDialog::setJogStep(double s)
{
    const int i = step_->findData(s);
    if (i >= 0)
        step_->setCurrentIndex(i);
}

void ToolChangeDialog::setPaperThickness(double t)
{
    paper_->setValue(t);
}

void ToolChangeDialog::log(const QString &line)
{
    log_->appendPlainText(line);
}

void ToolChangeDialog::sendAll(const std::vector<std::string> &lines, bool *ok)
{
    bool all = true;
    for (const auto &l : lines) {
        if (!link_ || !link_->isConnected()) {
            all = false;
            break;
        }
        // Cada orden espera su respuesta (y el final del movimiento con GRBL real)
        QString reply;
        lastOk_ = link_->sendSync(QString::fromStdString(l), &reply);
        lastReply_ = reply;
        if (!lastOk_) {
            all = false;
            break;
        }
    }
    if (ok)
        *ok = all;
    refreshPosition();
}

void ToolChangeDialog::refreshPosition()
{
    if (!link_ || !link_->isConnected()) {
        pos_->setText(QStringLiteral("—"));
        simInfo_->clear();
        return;
    }
    const QVector3D p = link_->workPosition();
    pos_->setText(QStringLiteral("X %1  Y %2  Z %3").arg(p.x(), 0, 'f', 3).arg(p.y(), 0, 'f', 3).arg(p.z(), 0, 'f', 3));
    if (auto *sim = qobject_cast<SimulatedMachineLink *>(link_))
        simInfo_->setText(QStringLiteral("Simulación: la punta está a %1 mm del cobre").arg(sim->tipGap(), 0, 'f', 3));
}

void ToolChangeDialog::jog(double dx, double dy, double dz)
{
    sendAll({machine::grbl::jog(dx, dy, dz, feed_->value())});
    if (!lastOk_)
        popup::warning(this, QStringLiteral("Movimiento detenido"), lastReply_);
}

void ToolChangeDialog::raiseToToolChange()
{
    sendAll({machine::grbl::jogToZ(machine_.toolChangeZ, machine_.maxFeedZ)});
}

bool ToolChangeDialog::probeZ()
{
    const auto *probe = continuityProbe(machine_);
    if (!probe || !link_ || !link_->isConnected())
        return false;
    if (!popup::question(this, QStringLiteral("Medir Z con la sonda"),
                         QStringLiteral("Antes de medir:\n\n• La pinza de la sonda está en la herramienta y el otro cable "
                                        "en el cobre (o la placa de contacto de %1 mm está bajo la punta).\n"
                                        "• La punta está a menos de %2 mm de la superficie.\n"
                                        "• El husillo está parado.\n\nSi no hay contacto, GRBL se detendrá con una alarma. "
                                        "¿Medir ahora?")
                             .arg(probe->plateThickness)
                             .arg(probe->maxTravel),
                         false, true))
        return false;
    bool ok = false;
    sendAll(machine::grbl::probeZ(*probe, machine_.safeZ), &ok);
    if (!ok) {
        popup::warning(this, QStringLiteral("La medición falló"),
                       QStringLiteral("%1\n\nCompruebe la pinza y que la punta esté cerca del cobre. Si la máquina "
                                      "quedó en alarma, desbloquéela ($X) antes de repetir.")
                           .arg(lastReply_));
        return false;
    }
    zSet_ = true;
    status_->setText(QStringLiteral("<span style='color:#1e8449'><b>Cero Z fijado con la sonda.</b></span>"));
    popup::info(this, QStringLiteral("Cero Z fijado"),
                QStringLiteral("Cero Z medido con la sonda. Retire la pinza de la herramienta antes de continuar."));
    return true;
}

void ToolChangeDialog::setZWithPaper()
{
    if (!link_ || !link_->isConnected())
        return;
    const double t = paper_->value();
    if (!popup::question(this, QStringLiteral("Fijar Z con el papel"),
                         QStringLiteral("¿La punta está rozando el papel de %1 mm? Se fijará Z = %1 en la posición "
                                        "actual y la herramienta subirá %2 mm.")
                             .arg(t)
                             .arg(std::max(0.5, machine_.safeZ)),
                         false, true))
        return;
    bool ok = false;
    sendAll(machine::grbl::paperZero(t, machine_.safeZ), &ok);
    if (ok) {
        zSet_ = true;
        status_->setText(QStringLiteral("<span style='color:#1e8449'><b>Cero Z fijado con el papel.</b> Retire el "
                                        "papel antes de continuar.</span>"));
        popup::info(this, QStringLiteral("Cero Z fijado"), QStringLiteral("Retire el papel antes de continuar."));
    }
}

void ToolChangeDialog::closeLater()
{
    later_ = true;
    QDialog::reject();
}

void ToolChangeDialog::reject()
{
    if (!stopped_)
        later_ = true;   // Esc o cerrar la ventana: no se pierde lo hecho
    QDialog::reject();
}

void ToolChangeDialog::setLaserOrigin(double x, double y)
{
    hasLaser_ = true;
    laserX_ = x;
    laserY_ = y;
    laserBox_->setVisible(true);
    if (laserTabs_->indexOf(laserHoleTab_) < 0)
        laserTabs_->insertTab(0, laserHoleTab_, QStringLiteral("Agujero de referencia"));
    laserTabs_->setCurrentWidget(laserHoleTab_);
    setLaserOriginSet(laserSet_);
}

void ToolChangeDialog::setLaserOriginSet(bool on)
{
    laserSet_ = on;
    if (!laserInfo_)
        return;
    laserInfo_->setText(
        QStringLiteral("El agujero de referencia está en <b>X %1 Y %2</b>. 1) Con el láser montado, muévalo (botones o "
                       "teclado) hasta que el haz, a la potencia mínima de enfoque o con su puntero, pase a través del "
                       "agujero. 2) Pulse «Fijar el origen del láser aquí»: esa posición pasa a ser la del agujero. "
                       "<b>Use gafas de protección para su láser.</b>%3")
            .arg(laserX_, 0, 'f', 2)
            .arg(laserY_, 0, 'f', 2)
            .arg(on ? QStringLiteral("<br><span style='color:#1e8449'><b>Origen del láser fijado.</b></span>")
                    : QString()));
}

bool ToolChangeDialog::assignLaserOrigin()
{
    if (!hasLaser_ || !link_ || !link_->isConnected())
        return false;
    const QVector3D p = link_->workPosition();
    if (!popup::question(this, QStringLiteral("Origen del láser"),
                         QStringLiteral("¿El haz del láser atraviesa el agujero de referencia? La posición actual "
                                        "(X %1 Y %2) pasará a ser X %3 Y %4 (desplazamiento de %5 mm).")
                             .arg(p.x(), 0, 'f', 3)
                             .arg(p.y(), 0, 'f', 3)
                             .arg(laserX_, 0, 'f', 3)
                             .arg(laserY_, 0, 'f', 3)
                             .arg(std::hypot(p.x() - laserX_, p.y() - laserY_), 0, 'f', 2),
                         false, true))
        return false;
    bool ok = false;
    sendAll({machine::grbl::setXYTo(laserX_, laserY_)}, &ok);
    if (!ok) {
        popup::warning(this, QStringLiteral("Origen del láser"), lastReply_);
        return false;
    }
    log(QStringLiteral("** Origen del láser fijado en el agujero de referencia (X %1 Y %2)").arg(laserX_, 0, 'f', 3).arg(laserY_, 0, 'f', 3));
    setLaserOriginSet(true);
    // Unos bordes marcados antes se midieron con el origen anterior: ya no valen
    if (edgesDone_) {
        clearLaserEdges();
        log(QStringLiteral("** Los bordes del láser marcados antes se descartan (el origen cambió)."));
    }
    return true;
}

void ToolChangeDialog::setLaserPointer(double s)
{
    pointerS_ = s;
    pointerBtn_->setVisible(true);
    pointerBtn_->setToolTip(QStringLiteral("Enciende el láser a S %1 (potencia mínima visible) para centrarlo en el agujero "
                                           "o marcar los bordes. Se apaga al soltarlo y al cerrar la ventana. Use gafas.")
                                .arg(s, 0, 'f', 0));
    laserBox_->setVisible(true);
}

bool ToolChangeDialog::setPointer(bool on)
{
    if (!link_ || !link_->isConnected())
        return false;
    bool ok = false;
    sendAll({on ? "M3 S" + std::to_string(static_cast<long>(std::lround(pointerS_))) : std::string("M5")}, &ok);
    if (ok || !on)
        pointerOn_ = on && ok;
    pointerBtn_->setChecked(pointerOn_);
    pointerBtn_->setText(pointerOn_ ? QStringLiteral("Apagar el puntero") : QStringLiteral("Puntero láser"));
    return ok;
}

void ToolChangeDialog::done(int r)
{
    if (pointerOn_)
        setPointer(false);   // nunca se queda encendido al cerrar
    QDialog::done(r);
}

void ToolChangeDialog::setLaserEdges(double width, double height, double spot,
                                     std::function<void(const calib::EdgeResult &)> onMeasured,
                                     const calib::EdgeResult *previous)
{
    hasLaserEdges_ = true;
    boardW_ = width;
    boardH_ = height;
    spot_ = std::max(0.0, spot);
    onEdges_ = std::move(onMeasured);
    laserBox_->setVisible(true);
    if (laserTabs_->indexOf(laserEdgeTab_) < 0)
        laserTabs_->addTab(laserEdgeTab_, QStringLiteral("Bordes inferior e izquierdo"));
    if (laserTabs_->indexOf(laserHoleTab_) < 0)
        laserTabs_->setCurrentWidget(laserEdgeTab_);
    edgeSpot_->setText(QStringLiteral("Compensar el radio del punto (%1 mm)").arg(spot_ / 2, 0, 'f', 3));
    bottomPts_.clear();
    leftPts_.clear();
    edgesDone_ = previous && previous->measured;
    if (edgesDone_) {
        edgeResult_ = *previous;
        bottomPts_ = previous->bottom;
        leftPts_ = previous->left;
    }
    refreshLaserEdges();
}

int ToolChangeDialog::laserEdgePointsPerEdge() const
{
    return edgeCount_->currentData().toInt();
}

void ToolChangeDialog::setLaserEdgePointsPerEdge(int n)
{
    const int i = edgeCount_->findData(n);
    if (i >= 0)
        edgeCount_->setCurrentIndex(i);
}

QPointF ToolChangeDialog::nextLaserEdgeTarget() const
{
    const int n = laserEdgePointsPerEdge();
    // Puntos sugeridos 3 mm dentro de la placa, repartidos por el centro de cada borde
    if (static_cast<int>(bottomPts_.size()) < n) {
        const int k = static_cast<int>(bottomPts_.size());
        return {boardW_ * (k + 1) / (n + 1), 3.0};
    }
    const int k = std::min(static_cast<int>(leftPts_.size()), n - 1);
    return {3.0, boardH_ * (k + 1) / (n + 1)};
}

bool ToolChangeDialog::goToNextLaserEdgePoint()
{
    if (!hasLaserEdges_ || !link_ || !link_->isConnected() || edgesDone_)
        return false;
    const QPointF p = nextLaserEdgeTarget();
    const double safe = std::max(machine_.safeZ, 3.0);
    bool ok = true;
    if (link_->workPosition().z() < safe - 1e-3)
        sendAll({machine::grbl::jogToZ(safe, machine_.maxFeedZ)}, &ok);
    if (ok)
        sendAll({machine::grbl::jogToXY(p.x(), p.y(), machine_.maxFeedXY)}, &ok);
    return ok;
}

bool ToolChangeDialog::markLaserEdgePoint()
{
    if (!hasLaserEdges_ || !link_ || !link_->isConnected() || edgesDone_)
        return false;
    const int n = laserEdgePointsPerEdge();
    const QVector3D p = link_->workPosition();
    // El punto ya no está sobre la placa: su centro queda medio punto fuera del borde
    const double half = edgeSpot_->isChecked() ? spot_ / 2 : 0.0;
    if (static_cast<int>(bottomPts_.size()) < n)
        bottomPts_.push_back(geo::Point(double(p.x()), p.y() + half));
    else if (static_cast<int>(leftPts_.size()) < n)
        leftPts_.push_back(geo::Point(p.x() + half, double(p.y())));
    else
        return false;
    log(QStringLiteral("** Borde del láser: punto X %1 Y %2").arg(p.x(), 0, 'f', 3).arg(p.y(), 0, 'f', 3));
    if (static_cast<int>(bottomPts_.size()) == n && static_cast<int>(leftPts_.size()) == n) {
        std::string err;
        const calib::EdgeResult r = calib::solveEdges({}, {}, bottomPts_, leftPts_, boardW_, boardH_, &err);
        if (!r.measured) {
            popup::warning(this, QStringLiteral("Bordes del láser"),
                           QString::fromStdString(err) + QStringLiteral("\n\nSe borran los puntos: vuelva a marcarlos."));
            clearLaserEdges();
            return false;
        }
        edgeResult_ = r;
        edgesDone_ = true;
        if (onEdges_)
            onEdges_(r);
        log(QStringLiteral("** Alineación del láser: giro %1°, desplazamiento X %2 Y %3")
                .arg(r.t.angleDeg(), 0, 'f', 3)
                .arg(r.t.tx, 0, 'f', 3)
                .arg(r.t.ty, 0, 'f', 3));
    }
    refreshLaserEdges();
    return true;
}

void ToolChangeDialog::clearLaserEdges()
{
    const bool was = edgesDone_;
    bottomPts_.clear();
    leftPts_.clear();
    edgesDone_ = false;
    edgeResult_ = calib::EdgeResult();
    if (was && onEdges_)
        onEdges_(edgeResult_);   // la alineación del láser deja de aplicarse
    refreshLaserEdges();
}

void ToolChangeDialog::refreshLaserEdges()
{
    if (!edgeState_)
        return;
    const int n = laserEdgePointsPerEdge();
    QString txt;
    if (edgesDone_) {
        const auto &r = edgeResult_;
        txt = QStringLiteral("<span style='color:#1e8449'><b>Alineación del láser medida:</b> giro %1°, desplazamiento "
                             "X %2 Y %3 mm.</span> Se aplica a los archivos de láser de esta cara.")
                  .arg(r.t.angleDeg(), 0, 'f', 3)
                  .arg(r.t.tx, 0, 'f', 3)
                  .arg(r.t.ty, 0, 'f', 3);
        if (std::fabs(r.squarenessDeg) > 0.3)
            txt += QStringLiteral(" <span style='color:#d35400'>Los dos bordes forman %1°: revise los puntos.</span>")
                       .arg(90 + r.squarenessDeg, 0, 'f', 2);
    } else {
        const bool bottom = static_cast<int>(bottomPts_.size()) < n;
        const int k = bottom ? static_cast<int>(bottomPts_.size()) : static_cast<int>(leftPts_.size());
        const QPointF s = nextLaserEdgeTarget();
        txt = QStringLiteral("Siguiente: borde <b>%1</b>, punto %2 de %3 (sugerido X %4 Y %5; muévase hacia %6 hasta "
                             "que el punto salga de la placa).")
                  .arg(bottom ? QStringLiteral("inferior") : QStringLiteral("izquierdo"))
                  .arg(k + 1)
                  .arg(n)
                  .arg(s.x(), 0, 'f', 1)
                  .arg(s.y(), 0, 'f', 1)
                  .arg(bottom ? QStringLiteral("Y−") : QStringLiteral("X−"));
    }
    edgeState_->setText(txt);
}

void ToolChangeDialog::setZCalibrated(bool on)
{
    zSet_ = on;
    if (on)
        status_->setText(QStringLiteral("<span style='color:#1e8449'><b>Cero Z ya fijado</b> antes de cerrar la ventana.</span>"));
}

void ToolChangeDialog::setReferencePoint(double x, double y, const QString &what)
{
    hasRef_ = true;
    refX_ = x;
    refY_ = y;
    refInfo_->setText(QStringLiteral("Punto de referencia: <b>X %1 Y %2</b> (%3). Fije el cero Z ahí.")
                          .arg(x, 0, 'f', 2)
                          .arg(y, 0, 'f', 2)
                          .arg(what.toHtmlEscaped()));
    refBtn_->setEnabled(refBtn_->property("conectado").toBool());
}

bool ToolChangeDialog::goToReference()
{
    if (!hasRef_ || !link_ || !link_->isConnected())
        return false;
    // Nunca de lado cerca de la placa: primero a la altura segura (o se queda más arriba)
    const double safe = std::max(machine_.safeZ, 3.0);
    bool ok = true;
    if (link_->workPosition().z() < safe - 1e-3)
        sendAll({machine::grbl::jogToZ(safe, machine_.maxFeedZ)}, &ok);
    if (ok)
        sendAll({machine::grbl::jogToXY(refX_, refY_, machine_.maxFeedXY)}, &ok);
    if (ok)
        log(QStringLiteral("** En el punto de referencia X %1 Y %2").arg(refX_, 0, 'f', 2).arg(refY_, 0, 'f', 2));
    return ok;
}

void ToolChangeDialog::showEvent(QShowEvent *e)
{
    QDialog::showEvent(e);
    if (shown_)
        return;
    shown_ = true;
    if (autoRef_ && hasRef_ && link_ && link_->isConnected())
        QTimer::singleShot(0, this, [this] { goToReference(); });
}

bool ToolChangeDialog::tryContinue()
{
    if ((hasLaser_ || hasLaserEdges_) && !laserSet_ && !edgesDone_
        && !popup::question(this, QStringLiteral("Origen del láser"),
                            QStringLiteral("No ha alineado el láser (agujero de referencia o bordes). Si el láser "
                                           "está desplazado respecto al husillo, la exposición saldrá corrida. "
                                           "¿Continuar igualmente?"),
                            false, false))
        return false;
    if (next_.recalibrateZ && !zSet_) {
        const QString how = link_ && link_->isConnected()
                                ? QStringLiteral("No ha vuelto a fijar el cero Z con la herramienta nueva.")
                                : QStringLiteral("¿Ya fijó el cero Z con la herramienta nueva en su programa de envío?");
        if (!popup::question(this, QStringLiteral("Cero Z"),
                             how + QStringLiteral("\n\nSi la herramienta nueva tiene otra longitud, cortará demasiado "
                                                  "hondo o en el aire. ¿Continuar igualmente?"),
                             false, false))
            return false;
    }
    return true;
}

} // namespace adza::app
