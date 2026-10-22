// SPDX-License-Identifier: MIT
#include "FlipDialog.h"

#include "Icons.h"

#include "CalibrationPage.h"
#include "Controls.h"
#include "SafetyDialogs.h"
#include "Theme.h"
#include "machine/GrblCommands.h"
#include "services/MachineLink.h"
#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QComboBox>
#include <QRadioButton>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

using board::MachiningSide;

namespace {
QString num(double v, int d = 3)
{
    return QString::number(v, 'f', d);
}

QString noticeHtml(const std::vector<calib::Notice> &ns)
{
    QStringList out;
    for (const auto &n : ns) {
        const QString color = n.level == calib::NoticeLevel::Critical ? QStringLiteral("#c0392b")
                              : n.level == calib::NoticeLevel::Warning ? QStringLiteral("#b9770e")
                                                                        : QStringLiteral("gray");
        const QString tag = n.level == calib::NoticeLevel::Critical ? QStringLiteral("CRÍTICO")
                            : n.level == calib::NoticeLevel::Warning ? QStringLiteral("Aviso")
                                                                      : QStringLiteral("Info");
        out << QStringLiteral("<span style='color:%1'><b>%2 — %3:</b> %4</span>")
                   .arg(color, tag, QString::fromStdString(n.title).toHtmlEscaped(),
                        QString::fromStdString(n.text).toHtmlEscaped());
    }
    return out.join(QStringLiteral("<br>"));
}
} // namespace

// ===========================================================================
// Dibujo
// ===========================================================================
FlipDiagram::FlipDiagram(ProjectModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    setMinimumSize(320, 170);
}

void FlipDiagram::paintEvent(QPaintEvent *)
{
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto &b = model_->workBoard();
    const auto &f = model_->calibration().fiducials;
    const double W = std::max(1.0, b.stockWidth), H = std::max(1.0, b.stockHeight);
    const double gap = 70, margin = 14;
    const double s = std::min((width() - 2 * margin - gap) / (2 * W), (height() - 2 * margin - 28) / H);
    const double bw = W * s, bh = H * s;
    const double y0 = margin + 18;
    const QRectF before(margin, y0, bw, bh), after(margin + bw + gap, y0, bw, bh);
    const QColor copper(0xD9, 0x8C, 0x4A), fr4(0x6E, 0x8B, 0x3D), text = theme::text();
    p.setPen(text);
    QFont fb = font();
    fb.setBold(true);
    p.setFont(fb);
    p.drawText(QRectF(before.left(), 0, bw, y0 - 2), Qt::AlignCenter, QStringLiteral("Cara superior"));
    p.drawText(QRectF(after.left(), 0, bw, y0 - 2), Qt::AlignCenter, QStringLiteral("Volteada (cara inferior)"));
    p.setFont(font());
    // Placas
    p.setPen(QPen(text, 1.2));
    p.setBrush(copper);
    p.drawRoundedRect(before, 3, 3);
    p.setBrush(copper.darker(115));
    p.drawRoundedRect(after, 3, 3);
    // Fiduciales (antes: posiciones de la cara superior; después: las de la inferior)
    const auto nTop = calib::nominalFiducials(f, b, MachiningSide::Top);
    const auto nBot = calib::nominalFiducials(f, b, MachiningSide::Bottom);
    auto toRect = [&](const QRectF &r, const geo::Point &q) { return QPointF(r.left() + q.x * s, r.bottom() - q.y * s); };
    p.setBrush(QColor(20, 24, 32));
    p.setPen(Qt::NoPen);
    for (size_t i = 0; i < nTop.size(); ++i) {
        const double rr = std::max(3.0, f.diameter / 2 * s);
        p.drawEllipse(toRect(before, nTop[i]), rr, rr);
        p.drawEllipse(toRect(after, nBot[i]), rr, rr);
    }
    p.setPen(Qt::white);
    for (size_t i = 0; i < nTop.size(); ++i) {
        p.drawText(toRect(before, nTop[i]) + QPointF(6, -4), QString::number(i + 1));
        p.drawText(toRect(after, nBot[i]) + QPointF(6, -4), QString::number(i + 1));
    }
    // Esquina marcada (la inferior izquierda de la cara superior): dónde acaba
    const bool aroundY = b.flipAxis == board::FlipAxis::AroundY;
    auto corner = [&](const QPointF &c) {
        p.setBrush(fr4);
        p.setPen(QPen(Qt::white, 1));
        p.drawEllipse(c, 6, 6);
    };
    corner(QPointF(before.left() + 8, before.bottom() - 8));
    corner(aroundY ? QPointF(after.right() - 8, after.bottom() - 8) : QPointF(after.left() + 8, after.top() + 8));
    // Origen X0 Y0 (siempre la esquina inferior izquierda del material)
    p.setPen(QPen(QColor(0xC0, 0x39, 0x2B), 2));
    for (const QRectF &r : {before, after}) {
        p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(16, 0));
        p.drawLine(r.bottomLeft(), r.bottomLeft() + QPointF(0, -16));
    }
    p.setPen(text);
    p.drawText(QRectF(before.left(), before.bottom() + 2, bw, 16), Qt::AlignLeft, QStringLiteral("X0 Y0"));
    p.drawText(QRectF(after.left(), after.bottom() + 2, bw, 16), Qt::AlignLeft, QStringLiteral("X0 Y0"));
    // Flecha del volteo
    const QPointF a(before.right() + 10, y0 + bh / 2), c(after.left() - 10, y0 + bh / 2);
    QPainterPath arc;
    arc.moveTo(a);
    arc.cubicTo(a + QPointF(15, -40), c + QPointF(-15, -40), c);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(theme::accent(), 2));
    p.drawPath(arc);
    p.drawLine(c, c + QPointF(-8, -6));
    p.drawLine(c, c + QPointF(-2, -10));
    p.drawText(QRectF(a.x(), y0 + bh / 2 + 4, c.x() - a.x(), 40), Qt::AlignHCenter | Qt::TextWordWrap,
               aroundY ? QStringLiteral("izq. ↔ der.") : QStringLiteral("atrás ↔ delante"));
}

// ===========================================================================
// Diálogo
// ===========================================================================
FlipDialog::FlipDialog(ProjectModel *model, CalibrationPage *calib, MachineLink *link,
                       const machine::MachineProfile &machine, QWidget *parent, bool fresh)
    : QDialog(parent), model_(model), calib_(calib), link_(link), machine_(machine)
{
    setWindowTitle(QStringLiteral("Voltear la placa (doble cara)"));
    resize(920, 860);
    auto *v = new QVBoxLayout(this);
    const auto &b = model_->workBoard();
    auto *head = new QLabel(QStringLiteral(
        "<b>La cara superior está terminada.</b> Antes de seguir con la cara inferior hay que voltear la placa y "
        "volver a encontrar los fiduciales desde abajo."));
    head->setWordWrap(true);
    v->addWidget(head);

    auto *top = new QHBoxLayout;
    auto *diagram = new FlipDiagram(model_);
    diagram->setObjectName(QStringLiteral("dibujoVolteo"));
    top->addWidget(diagram, 1);
    auto *steps = new QLabel(QStringLiteral(
        "<ol style='margin-left:-20px'>"
        "<li>Suba la herramienta y pare el husillo (botón de abajo). Aspire el polvo.</li>"
        "<li>%1</li>"
        "<li>Sujétela sin tapar los fiduciales.</li>"
        "<li>Con soportes fijos no hace falta medir (puede comprobar uno o dos fiduciales). Si elige medir de nuevo, "
        "vaya a cada fiducial y céntrelo (a ojo) o mídalo con la sonda 3D.</li>"
        "<li>Revise el resultado y pulse «Continuar».</li></ol>")
                                 .arg(QString::fromStdString(calib::flipInstructions(b.flipAxis)).toHtmlEscaped()));
    steps->setWordWrap(true);
    steps->setTextFormat(Qt::RichText);
    top->addWidget(steps, 1);
    v->addLayout(top);

    // --- Cómo se recupera la posición ----------------------------------------------------
    auto *gMode = new QGroupBox(QStringLiteral("Posición de la placa volteada"));
    auto *gm = new QVBoxLayout(gMode);
    fixed_ = new QRadioButton(QStringLiteral("Soportes fijos: los agujeros de sujeción son simétricos, la placa vuelve a la "
                                             "misma posición y se usa la alineación de la cara superior"));
    fixed_->setObjectName(QStringLiteral("volteoSoportesFijos"));
    remeasure_ = new QRadioButton;
    remeasure_->setObjectName(QStringLiteral("volteoMedir"));
    modeInfo_ = new QLabel;
    modeInfo_->setWordWrap(true);
    modeInfo_->setTextFormat(Qt::RichText);
    modeInfo_->setContentsMargins(22, 0, 0, 0);
    orientation_ = new QCheckBox(QStringLiteral("Marqué una esquina antes de voltear y ha quedado donde indica el dibujo "
                                                "(círculo verde)"));
    orientation_->setObjectName(QStringLiteral("orientacionComprobada"));
    orientation_->setToolTip(QStringLiteral("Con agujeros simétricos la placa también entra volteada sobre el otro eje: "
                                            "solo se nota mirando la esquina marcada."));
    gm->addWidget(fixed_);
    gm->addWidget(modeInfo_);
    gm->addWidget(remeasure_);
    gm->addWidget(orientation_);
    v->addWidget(gMode);

    // --- Fiduciales y movimiento --------------------------------------------------
    auto *mid = new QHBoxLayout;
    auto *gFid = new QGroupBox(QStringLiteral("Fiduciales desde la cara inferior"));
    gFid_ = gFid;
    auto *fl = new QVBoxLayout(gFid);
    table_ = new QTableWidget(0, 4);
    table_->setObjectName(QStringLiteral("fiducialesVolteo"));
    table_->setHorizontalHeaderLabels({QStringLiteral("Fiducial"), QStringLiteral("Previsto"), QStringLiteral("Medido"),
                                       QStringLiteral("Error")});
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    fl->addWidget(table_, 1);
    auto *fb = new QHBoxLayout;
    auto *bGo = new QPushButton(QStringLiteral("Ir al previsto"));
    auto *bHere = new QPushButton(QStringLiteral("Fijar aquí (a ojo)"));
    bHere->setObjectName(QStringLiteral("fijarFiducial"));
    probeBtn_ = new QPushButton(QStringLiteral("Medir con sonda 3D"));
    probeBtn_->setObjectName(QStringLiteral("sondearFiducial"));
    auto *bClear = new QPushButton(QStringLiteral("Borrar"));
    fb->addWidget(bGo);
    fb->addWidget(bHere);
    fb->addWidget(probeBtn_);
    fb->addWidget(bClear);
    fl->addLayout(fb);
    edgesBtn_ = new QPushButton(QStringLiteral("Medir los bordes de la cara inferior (sonda 3D)"));
    edgesBtn_->setObjectName(QStringLiteral("bordesVolteo"));
    fl->addWidget(edgesBtn_);
    const bool wide = model_->calibration().fiducials.kind == board::FiducialKind::Wide;
    bool has3D = false;
    for (const auto &pr : machine_.probes)
        has3D = has3D || pr.type == machine::ProbeType::Mechanical3D;
    probeBtn_->setEnabled(wide && has3D);
    probeBtn_->setToolTip(wide && has3D ? QStringLiteral("La bola de la sonda 3D toca la pared del agujero en 3 puntos")
                                        : QStringLiteral("Necesita fiduciales anchos y una sonda 3D en el perfil"));
    mid->addWidget(gFid, 3);

    auto *gMove = new QGroupBox(QStringLiteral("Mover"));
    auto *ml = new QVBoxLayout(gMove);
    auto *pad = new JogPad;
    ml->addWidget(pad);
    auto *sr = new QHBoxLayout;
    sr->addWidget(new QLabel(QStringLiteral("Paso:")));
    step_ = new QComboBox;
    for (double st : {0.01, 0.05, 0.1, 0.5, 1.0, 5.0})
        step_->addItem(QString::number(st).replace(QLatin1Char('.'), QLatin1Char(',')) + QStringLiteral(" mm"), st);
    step_->setCurrentIndex(2);
    sr->addWidget(step_);
    ml->addLayout(sr);
    pos_ = new QLabel;
    pos_->setObjectName(QStringLiteral("textoSecundario"));
    ml->addWidget(pos_);
    auto *bRaise = new QPushButton(QStringLiteral("Subir a la altura de cambio"));
    ml->addWidget(bRaise);
    keys_ = new QCheckBox(QStringLiteral("Mover con el teclado"));
    keys_->setObjectName(QStringLiteral("tecladoVolteo"));
    keys_->setToolTip(QStringLiteral("Mantener pulsada una tecla de movimiento mueve la máquina; al soltarla se detiene."));
    ml->addWidget(keys_);
    mid->addWidget(gMove, 2);
    v->addLayout(mid, 1);

    // --- Mapa de alturas de la cara inferior -----------------------------------------
    auto *hm = new QHBoxLayout;
    hmInfo_ = new QLabel;
    hmInfo_->setWordWrap(true);
    hmInfo_->setTextFormat(Qt::RichText);
    hmBtn_ = new QPushButton(QStringLiteral("Medir el mapa de alturas de esta cara"));
    auto *hmArea = new QPushButton(icons::icon(QStringLiteral("grid")), QStringLiteral("Zona del mapa…"));
    hmArea->setObjectName(QStringLiteral("zonaMapaVolteo"));
    hmArea->setToolTip(QStringLiteral("Cambiar la posición, el tamaño y los puntos del mapa de alturas de esta cara"));
    connect(hmArea, &QPushButton::clicked, this, &FlipDialog::editHeightMapArea);
    hm->addWidget(hmInfo_, 1);
    hm->addWidget(hmArea);
    hm->addWidget(hmBtn_);
    v->addLayout(hm);

    result_ = new QLabel;
    result_->setObjectName(QStringLiteral("resultadoVolteo"));
    result_->setWordWrap(true);
    result_->setTextFormat(Qt::RichText);
    v->addWidget(result_);

    auto *foot = new QHBoxLayout;
    auto *cancel = new QPushButton(QStringLiteral("Detener el trabajo"));
    theme::setRole(cancel, theme::Role::Danger);
    auto *later = new QPushButton(QStringLiteral("Cerrar y seguir después"));
    later->setObjectName(QStringLiteral("cerrarVolteoDespues"));
    later->setToolTip(QStringLiteral("Cierra la ventana sin perder lo medido (también con Esc). Para volver, pulse "
                                     "«Reanudar» en Dispositivo."));
    connect(later, &QPushButton::clicked, this, &FlipDialog::closeLater);
    continue_ = new QPushButton(QStringLiteral("Continuar con la cara inferior"));
    continue_->setObjectName(QStringLiteral("continuarVolteo"));
    theme::setRole(continue_, theme::Role::Primary);
    foot->addWidget(cancel);
    foot->addStretch();
    foot->addWidget(later);
    foot->addWidget(continue_);
    v->addLayout(foot);

    connect(table_, &QTableWidget::currentCellChanged, this, [this](int r) {
        if (r >= 0)
            selected_ = r;
    });
    connect(bGo, &QPushButton::clicked, this, &FlipDialog::goToSelected);
    connect(bHere, &QPushButton::clicked, this, &FlipDialog::assignSelected);
    connect(probeBtn_, &QPushButton::clicked, this, &FlipDialog::probeSelected);
    connect(bClear, &QPushButton::clicked, this, &FlipDialog::clearSelected);
    connect(bRaise, &QPushButton::clicked, this, &FlipDialog::raiseToChangeHeight);
    connect(hmBtn_, &QPushButton::clicked, this, &FlipDialog::measureHeightMap);
    connect(edgesBtn_, &QPushButton::clicked, this, &FlipDialog::measureEdges);
    connect(fixed_, &QRadioButton::toggled, this, &FlipDialog::refresh);
    connect(orientation_, &QCheckBox::toggled, this, &FlipDialog::refresh);
    connect(pad, &JogPad::jog, this, [this](int dx, int dy) {
        const double st = step_->currentData().toDouble();
        calib_->jog(dx * st, dy * st, 0);
        refresh();
    });
    connect(pad, &JogPad::jogZ, this, [this](int dz) {
        calib_->jog(0, 0, dz * step_->currentData().toDouble());
        refresh();
    });
    connect(pad, &JogPad::home, this, [this] {
        calib_->goTo(0, 0);
        refresh();
    });
    connect(cancel, &QPushButton::clicked, this, [this] {
        stopped_ = true;
        QDialog::reject();
    });
    connect(continue_, &QPushButton::clicked, this, [this] {
        if (tryContinue())
            accept();
    });
    if (link_)
        connect(link_, &MachineLink::positionChanged, this, &FlipDialog::refresh);

    // La placa se acaba de voltear: se mide en la cara inferior y se olvida lo
    // que hubiera de esa cara (de otra placa o de antes del volteo)
    setProperty("tecladoMovimiento", true);   // la pestaña Dispositivo atiende las teclas aquí
    calib_->setSide(MachiningSide::Bottom);
    const int n = static_cast<int>(model_->calibration().fiducials.positions.size());
    if (fresh) {
        calib_->resetSimulatedBoard();   // máquina simulada: la placa volteada (sin efecto con la real)
        for (int i = 0; i < n; ++i)
            calib_->clearFiducial(i);
        if (model_->calibration().side(MachiningSide::Bottom).heightMap.measured())
            calib_->clearHeightMap();
        if (model_->calibration().side(MachiningSide::Bottom).edges.measured)
            calib_->clearEdges();
    }
    const auto &st = model_->calibration().settings;
    remeasure_->setText(st.align == calib::AlignMethod::Edges
                            ? QStringLiteral("Medir de nuevo los bordes desde la cara inferior (sonda 3D)")
                            : QStringLiteral("Medir de nuevo los fiduciales desde la cara inferior"));
    (st.shareAlignment ? fixed_ : remeasure_)->setChecked(true);
    refresh();
    if (n > 0)
        table_->setCurrentCell(0, 0);
}

calib::FlipCheck FlipDialog::check() const
{
    const auto &c = model_->calibration();
    return calib::checkFlip(c.fiducials, model_->workBoard(), c.side(MachiningSide::Bottom).fiducials);
}

void FlipDialog::refresh()
{
    const auto &c = model_->calibration();
    const auto nominal = calib::nominalFiducials(c.fiducials, model_->workBoard(), MachiningSide::Bottom);
    const auto &meas = c.side(MachiningSide::Bottom).fiducials;
    const calib::FlipCheck chk = check();
    const bool fixedEarly = fixed_->isChecked();
    const calib::Rigid2D *topAlign = nullptr;
    {
        const auto &tp = c.side(MachiningSide::Top);
        if (c.settings.align == calib::AlignMethod::Fiducials && tp.fiducialFit.ok)
            topAlign = &tp.fiducialFit.t;
        else if (c.settings.align == calib::AlignMethod::Edges && tp.edges.measured)
            topAlign = &tp.edges.t;
    }
    table_->setRowCount(static_cast<int>(nominal.size()));
    int k = 0;
    for (size_t i = 0; i < nominal.size(); ++i) {
        const bool m = i < meas.size() && meas[i].measured;
        QString err;
        if (m && fixedEarly && topAlign) {
            // Soportes fijos: distancia a donde lo pone la alineación de la cara superior
            const geo::Point pr = topAlign->apply(nominal[i]);
            err = num(std::hypot(meas[i].x - pr.x, meas[i].y - pr.y)) + QStringLiteral(" mm");
        } else if (m && !fixedEarly && chk.fit.ok) {
            const geo::Point pr = chk.fit.t.apply(nominal[i]);
            err = num(std::hypot(meas[i].x - pr.x, meas[i].y - pr.y)) + QStringLiteral(" mm");
        }
        const QStringList cells = {QString::number(i + 1),
                                   QStringLiteral("X %1  Y %2").arg(num(nominal[i].x, 2), num(nominal[i].y, 2)),
                                   m ? QStringLiteral("X %1  Y %2%3")
                                           .arg(num(meas[i].x), num(meas[i].y),
                                                meas[i].byProbe ? QStringLiteral(" (sonda)") : QStringLiteral(" (a ojo)"))
                                     : QStringLiteral("—"),
                                   err};
        for (int col = 0; col < 4; ++col) {
            auto *it = table_->item(static_cast<int>(i), col);
            if (!it) {
                it = new QTableWidgetItem;
                table_->setItem(static_cast<int>(i), col, it);
            }
            it->setText(cells[col]);
        }
        k += m;
    }
    if (link_ && link_->isConnected()) {
        const QVector3D p = link_->workPosition();
        pos_->setText(QStringLiteral("X %1  Y %2  Z %3").arg(num(p.x()), num(p.y()), num(p.z())));
    }
    QString res;
    if (chk.measured >= 2 && chk.fit.ok)
        res = QStringLiteral("<b>Ajuste:</b> giro %1°, desplazamiento X %2 Y %3 mm, error máx. %4 mm (%5 fiduciales).<br>")
                  .arg(num(chk.fit.t.angleDeg(), 3), num(chk.fit.t.tx), num(chk.fit.t.ty), num(chk.fit.maxResidual))
                  .arg(chk.measured);
    res += noticeHtml(chk.notices);
    result_->setText(res);
    const bool hmOn = c.settings.heightMap;
    const bool hmMeasured = c.side(MachiningSide::Bottom).heightMap.measured();
    hmInfo_->setText(!hmOn ? QStringLiteral("<span style='color:gray'>Mapa de alturas desactivado.</span>")
                     : hmMeasured
                         ? QStringLiteral("<span style='color:#1E8449'>Mapa de alturas de la cara inferior medido.</span>")
                         : QStringLiteral("<span style='color:#b9770e'><b>Mapa de alturas:</b> la cara inferior está sin "
                                          "medir (el de la superior no vale para esta cara).</span>"));
    hmBtn_->setVisible(hmOn);
    // Modo: soportes fijos (alineación de la cara superior) o medir de nuevo
    const bool fixedMode = fixed_->isChecked();
    const bool edges = c.settings.align == calib::AlignMethod::Edges;
    gFid_->setTitle(fixedMode ? QStringLiteral("Comprobación opcional con fiduciales")
                    : edges   ? QStringLiteral("Bordes desde la cara inferior")
                              : QStringLiteral("Fiduciales desde la cara inferior"));
    table_->setVisible(!edges || fixedMode);
    edgesBtn_->setVisible(!fixedMode && edges);
    const calib::Rigid2D *topT = nullptr;
    {
        const auto &top = c.side(MachiningSide::Top);
        if (c.settings.align == calib::AlignMethod::Fiducials && top.fiducialFit.ok)
            topT = &top.fiducialFit.t;
        else if (edges && top.edges.measured)
            topT = &top.edges.t;
    }
    modeInfo_->setText(topT ? QStringLiteral("<span style='color:gray'>Alineación de la cara superior (%1): giro %2°, "
                                             "desplazamiento X %3 Y %4 mm.</span>")
                                  .arg(QString::fromUtf8(calib::alignMethodName(c.settings.align)))
                                  .arg(num(topT->angleDeg(), 3), num(topT->tx), num(topT->ty))
                            : QStringLiteral("<span style='color:gray'>La cara superior no tiene alineación medida: la "
                                             "inferior se fabrica sin corrección (la posición la fijan los "
                                             "soportes).</span>"));
    if (fixedMode && chk.measured > 0 && topT) {
        // Comprobación: ¿la alineación de arriba predice dónde están los fiduciales vistos desde abajo?
        double worst = 0;
        for (size_t i = 0; i < nominal.size() && i < meas.size(); ++i)
            if (meas[i].measured) {
                const geo::Point pr = topT->apply(nominal[i]);
                worst = std::max(worst, std::hypot(meas[i].x - pr.x, meas[i].y - pr.y));
            }
        const double lim = c.fiducials.kind == board::FiducialKind::Fine ? 0.25 : 0.08;
        res = QStringLiteral("<b>Comprobación:</b> los fiduciales medidos quedan a %1 mm como máximo de donde los pone "
                             "la alineación de la cara superior%2")
                  .arg(num(worst))
                  .arg(worst > lim ? QStringLiteral(" — <span style='color:#c0392b'><b>demasiado:</b> la placa no volvió "
                                                    "a la misma posición; elija «Medir de nuevo».</span>")
                                   : QStringLiteral(": la placa volvió a su sitio."));
        result_->setText(res);
        verifyError_ = worst;
    } else {
        verifyError_ = 0;
        if (fixedMode)
            result_->setText(QStringLiteral("<span style='color:gray'>Con soportes fijos no hace falta medir. Si quiere, "
                                            "compruebe uno o dos fiduciales.</span>"));
        else if (edges) {
            const auto &e = c.side(MachiningSide::Bottom).edges;
            result_->setText(e.measured ? QStringLiteral("<b>Bordes:</b> giro %1°, esquina superior derecha X %2 Y %3.")
                                              .arg(num(e.angleDeg, 3), num(e.corner.x), num(e.corner.y))
                                        : QStringLiteral("<span style='color:#b9770e'>Mida los bordes de la cara "
                                                         "inferior.</span>"));
        }
    }
    continue_->setEnabled(orientation_->isChecked());
    continue_->setToolTip(orientation_->isChecked() ? QString()
                                                    : QStringLiteral("Compruebe antes la esquina marcada"));
    continue_->setText(QStringLiteral("Continuar con la cara inferior"));
}

void FlipDialog::setMode(Mode m)
{
    (m == Mode::FixedSupports ? fixed_ : remeasure_)->setChecked(true);
    refresh();
}

FlipDialog::Mode FlipDialog::mode() const
{
    return fixed_->isChecked() ? Mode::FixedSupports : Mode::Remeasure;
}

void FlipDialog::setOrientationConfirmed(bool on)
{
    orientation_->setChecked(on);
}

bool FlipDialog::measureEdges()
{
    const bool ok = calib_->measureEdges();
    refresh();
    return ok;
}

QString FlipDialog::summary() const
{
    const auto &c = model_->calibration();
    if (mode() == Mode::FixedSupports)
        return QStringLiteral("soportes fijos: se usa la alineación de la cara superior (%1)")
            .arg(QString::fromUtf8(calib::alignMethodName(c.settings.align)));
    if (c.settings.align == calib::AlignMethod::Edges)
        return QStringLiteral("bordes medidos de nuevo desde la cara inferior");
    const auto chk = check();
    return QStringLiteral("fiduciales medidos desde abajo (%1), giro %2°, desplazamiento X %3 Y %4 mm")
        .arg(chk.measured)
        .arg(num(chk.fit.t.angleDeg(), 3), num(chk.fit.t.tx), num(chk.fit.t.ty));
}

void FlipDialog::raiseToChangeHeight()
{
    if (!link_)
        return;
    QString reply;
    link_->sendSync(QStringLiteral("M5"), &reply);
    link_->sendSync(QString::fromStdString(machine::grbl::jogToZ(machine_.toolChangeZ, machine_.maxFeedZ)), &reply);
    refresh();
}

void FlipDialog::selectFiducial(int index)
{
    if (index >= 0 && index < table_->rowCount()) {
        selected_ = index;
        table_->setCurrentCell(index, 0);
    }
}

void FlipDialog::goToSelected()
{
    calib_->goToFiducial(selected_);
    refresh();
}

bool FlipDialog::assignSelected()
{
    const bool ok = calib_->assignFiducial(selected_);
    refresh();
    if (ok && selected_ + 1 < table_->rowCount())
        selectFiducial(selected_ + 1);
    return ok;
}

bool FlipDialog::probeSelected()
{
    const bool ok = calib_->probeFiducial(selected_);
    refresh();
    if (ok && selected_ + 1 < table_->rowCount())
        selectFiducial(selected_ + 1);
    return ok;
}

void FlipDialog::clearSelected()
{
    calib_->clearFiducial(selected_);
    refresh();
}

bool FlipDialog::measureHeightMap()
{
    const bool ok = calib_->measureHeightMap();
    refresh();
    return ok;
}

void FlipDialog::closeLater()
{
    later_ = true;
    QDialog::reject();
}

void FlipDialog::reject()
{
    if (!stopped_)
        later_ = true;   // Esc o cerrar la ventana: se conserva lo medido
    QDialog::reject();
}

void FlipDialog::editHeightMapArea()
{
    calib_->editHeightMapArea(this);
    refresh();
}

bool FlipDialog::tryContinue()
{
    if (!orientation_->isChecked()) {
        popup::warning(this, QStringLiteral("Volteo"),
                       QStringLiteral("Compruebe que la esquina marcada quedó donde indica el dibujo y marque la casilla. "
                                      "Con agujeros de sujeción simétricos la placa entra también volteada sobre el otro "
                                      "eje, y la cara inferior saldría girada 180°."));
        return false;
    }
    auto st = model_->calibration().settings;
    if (mode() == Mode::FixedSupports) {
        const double lim = model_->calibration().fiducials.kind == board::FiducialKind::Fine ? 0.25 : 0.08;
        if (verifyError_ > lim) {
            popup::warning(this, QStringLiteral("Volteo"),
                           QStringLiteral("Los fiduciales comprobados quedan a %1 mm de donde los pone la alineación de "
                                          "la cara superior: la placa no volvió a la misma posición. Elija «Medir de "
                                          "nuevo».")
                               .arg(num(verifyError_)));
            return false;
        }
        // Lo medido abajo solo era una comprobación: la cara inferior usa la alineación de la superior
        const int n = static_cast<int>(model_->calibration().fiducials.positions.size());
        for (int i = 0; i < n; ++i)
            calib_->clearFiducial(i);
        if (!st.shareAlignment) {
            st.shareAlignment = true;
            model_->setCorrectionSettings(st);
        }
        return true;
    }
    if (st.align == calib::AlignMethod::Edges) {
        if (!model_->calibration().side(MachiningSide::Bottom).edges.measured) {
            popup::warning(this, QStringLiteral("Volteo"), QStringLiteral("Mida antes los bordes de la cara inferior."));
            return false;
        }
        return true;
    }
    const calib::FlipCheck chk = check();
    if (chk.ok()) {
        if (st.align != calib::AlignMethod::Fiducials) {
            // Se midió, pero la alineación elegida no la usaría: se activa
            st.align = calib::AlignMethod::Fiducials;
            model_->setCorrectionSettings(st);
        }
        return true;
    }
    for (const auto &n : chk.notices)
        if (n.level == calib::NoticeLevel::Critical) {
            popup::warning(this, QStringLiteral("Volteo"),
                           QStringLiteral("%1\n\n%2").arg(QString::fromStdString(n.title), QString::fromStdString(n.text)));
            return false;
        }
    return popup::question(this, QStringLiteral("Continuar sin alinear"),
                           QStringLiteral("No hay al menos 2 fiduciales medidos: la cara inferior se fabricará sin "
                                          "alinear con la superior (solo si la placa volvió exactamente al mismo sitio). "
                                          "¿Continuar de todos modos?"),
                           false, 0);
}

} // namespace adza::app
