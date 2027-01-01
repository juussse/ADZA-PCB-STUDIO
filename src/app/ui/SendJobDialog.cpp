// SPDX-License-Identifier: MIT
#include "SendJobDialog.h"

#include "SafetyDialogs.h"
#include "Theme.h"
#include "gcode/GcodeProgram.h"
#include "services/GcodeExport.h"
#include "services/ProjectModel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

namespace {
QLabel *rich(const QString &t = {})
{
    auto *l = new QLabel(t);
    l->setWordWrap(true);
    l->setTextFormat(Qt::RichText);
    return l;
}

QLabel *heading(const QString &t)
{
    auto *l = new QLabel(t.toUpper());
    l->setObjectName(QStringLiteral("tituloTarjeta"));
    return l;
}

QString n2(double v, int d = 2)
{
    return QString::number(v, 'f', d).replace(QLatin1Char('.'), QLatin1Char(','));
}

const char *sideWord(board::MachiningSide s)
{
    return s == board::MachiningSide::Top ? "superior" : "inferior";
}
} // namespace

SendJobDialog::SendJobDialog(ProjectModel *model, Job job, ReloadFn reload, QWidget *parent)
    : QDialog(parent), model_(model), job_(std::move(job)), reload_(std::move(reload))
{
    setWindowTitle(QStringLiteral("Enviar a la CNC"));
    setModal(true);
    setMinimumWidth(860);
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto *body = new QWidget;
    auto *bh = new QHBoxLayout(body);
    bh->setContentsMargins(20, 18, 20, 12);
    bh->setSpacing(22);

    // --- Izquierda: resumen ----------------------------------------------------
    auto *left = new QVBoxLayout;
    left->addWidget(heading(QStringLiteral("Trabajo")));
    summary_ = rich();
    summary_->setObjectName(QStringLiteral("resumenEnvio"));
    summary_->setMinimumWidth(250);
    left->addWidget(summary_);
    left->addStretch(1);
    bh->addLayout(left, 2);

    // --- Derecha: correcciones, avisos y comprobaciones --------------------------
    auto *right = new QVBoxLayout;
    right->setSpacing(6);
    buildCorrections(right);
    right->addSpacing(6);
    right->addWidget(heading(QStringLiteral("Avisos")));
    notices_ = rich();
    notices_->setObjectName(QStringLiteral("avisosEnvio"));
    right->addWidget(notices_);
    risk_ = new QCheckBox(QStringLiteral("Entiendo el riesgo del aviso crítico y quiero enviar de todos modos"));
    risk_->setObjectName(QStringLiteral("aceptarRiesgo"));
    right->addWidget(risk_);
    connect(risk_, &QCheckBox::toggled, this, &SendJobDialog::updateSend);
    right->addSpacing(6);
    right->addWidget(heading(QStringLiteral("Antes de empezar")));
    const auto &first = job_.files.front();
    for (const QString &t : safetyChecklistItems(first, fileUsesLaser(first))) {
        auto *c = new QCheckBox(t);
        checks_.push_back(c);
        right->addWidget(c);
        connect(c, &QCheckBox::toggled, this, &SendJobDialog::updateSend);
    }
    auto *estop = rich(QStringLiteral("<span style='color:#a33'>Una parada por software nunca sustituye al paro de "
                                      "emergencia físico.</span>"));
    right->addWidget(estop);
    right->addStretch(1);
    bh->addLayout(right, 3);
    root->addWidget(body, 1);

    // --- Pie ----------------------------------------------------------------------
    auto *foot = new QFrame;
    foot->setObjectName(QStringLiteral("pieDialogo"));
    auto *fh = new QHBoxLayout(foot);
    fh->setContentsMargins(20, 12, 20, 12);
    fh->addWidget(rich(job_.simulated ? QStringLiteral("<span style='color:gray'>Máquina simulada: es un ensayo, no se mueve "
                                                       "nada real.</span>")
                                      : QString()),
                  1);
    auto *cancel = new QPushButton(QStringLiteral("Cancelar"));
    send_ = new QPushButton;
    send_->setObjectName(QStringLiteral("confirmarEnvio"));
    theme::setRole(send_, theme::Role::Primary);
    send_->setDefault(true);
    fh->addWidget(cancel);
    fh->addWidget(send_);
    root->addWidget(foot);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(send_, &QPushButton::clicked, this, [this] {
        if (canSend())
            accept();
    });
    refresh();
    adjustSize();
}

void SendJobDialog::buildCorrections(QVBoxLayout *v)
{
    v->addWidget(heading(QStringLiteral("Correcciones")));
    heightMap_ = new QCheckBox(QStringLiteral("Mapa de alturas (corrige la Z punto a punto)"));
    heightMap_->setObjectName(QStringLiteral("envioMapa"));
    v->addWidget(heightMap_);
    hmState_ = rich();
    hmState_->setContentsMargins(24, 0, 0, 4);
    v->addWidget(hmState_);
    alignRow_ = new QWidget;
    auto *ar = new QHBoxLayout(alignRow_);
    ar->setContentsMargins(0, 0, 0, 0);
    ar->setSpacing(4);
    ar->addWidget(new QLabel(QStringLiteral("Alineación:")));
    align_ = new QButtonGroup(this);
    const char *names[] = {"Ninguna", "Fiduciales", "Bordes"};
    for (int i = 0; i < 3; ++i) {
        auto *b = new QPushButton(QString::fromUtf8(names[i]));
        b->setCheckable(true);
        b->setObjectName(QStringLiteral("envioAlineacion%1").arg(i));
        align_->addButton(b, i);
        ar->addWidget(b);
    }
    ar->addStretch(1);
    v->addWidget(alignRow_);
    alignState_ = rich();
    alignState_->setContentsMargins(24, 0, 0, 4);
    v->addWidget(alignState_);
    share_ = new QCheckBox(QStringLiteral("La misma alineación en las dos caras (la placa se voltea entre los mismos ejes)"));
    share_->setObjectName(QStringLiteral("envioCompartida"));
    v->addWidget(share_);
    if (!job_.project) {
        for (QWidget *w : {static_cast<QWidget *>(heightMap_), alignRow_, static_cast<QWidget *>(share_)})
            w->setEnabled(false);
        v->addWidget(rich(QStringLiteral("<span style='color:gray'>Este trabajo (archivo externo, sección ya corregida o taladrado "
                                         "de fiduciales) se envía tal cual: sus correcciones, si las lleva, se aplicaron "
                                         "al cargarlo.</span>")));
    }
    connect(heightMap_, &QCheckBox::toggled, this, [this] { storeCorrections(); });
    connect(share_, &QCheckBox::toggled, this, [this] { storeCorrections(); });
    connect(align_, &QButtonGroup::idToggled, this, [this](int, bool on) {
        if (on)
            storeCorrections();
    });
}

void SendJobDialog::storeCorrections()
{
    if (updating_ || !job_.project)
        return;
    const calib::CorrectionSettings before = model_->calibration().settings;
    calib::CorrectionSettings s = before;
    s.heightMap = heightMap_->isChecked();
    s.align = static_cast<calib::AlignMethod>(std::max(0, align_->checkedId()));
    s.shareAlignment = share_->isChecked();
    model_->setCorrectionSettings(s);
    // El G-code se vuelve a generar con las correcciones elegidas. Si no se puede, se vuelve a lo
    // anterior: lo marcado en el diálogo es siempre lo que se envía
    if (reload_ && !reload_(job_))
        model_->setCorrectionSettings(before);
    refresh();
}

void SendJobDialog::refresh()
{
    updating_ = true;
    const auto &cal = model_->calibration();
    heightMap_->setChecked(cal.settings.heightMap);
    if (auto *b = align_->button(static_cast<int>(cal.settings.align)))
        b->setChecked(true);
    share_->setChecked(cal.settings.shareAlignment);
    updating_ = false;

    // Resumen
    double secs = 0;
    int changes = 0, flips = 0;
    QStringList rows;
    for (const auto &f : job_.files) {
        secs += f.estimatedSeconds;
        changes += f.toolChange;
        flips += f.sideChange;
        rows << QStringLiteral("%1. %2 <span style='color:gray'>(%3, cara %4)</span>")
                    .arg(f.index + 1)
                    .arg(QString::fromStdString(f.firstTool.empty() ? f.title : f.firstTool).toHtmlEscaped())
                    .arg(QString::fromStdString(gcode::formatDuration(f.estimatedSeconds)))
                    .arg(QString::fromUtf8(sideWord(f.side)));
    }
    const auto &b = model_->workBoard();
    summary_->setText(QStringLiteral("<p style='font-size:12pt'><b>%1</b></p>"
                                     "<p>%2 archivo(s) · %3 cambio(s) de herramienta%4<br>"
                                     "Tiempo estimado <b>%5</b><br>Material %6 × %7 mm</p>"
                                     "<p><b>Máquina</b><br>%8</p><p><b>Archivos, en orden</b><br>%9</p>")
                          .arg(job_.source.toHtmlEscaped())
                          .arg(job_.files.size())
                          .arg(changes)
                          .arg(flips ? QStringLiteral(" · %1 volteo(s)").arg(flips) : QString())
                          .arg(QString::fromStdString(gcode::formatDuration(secs)))
                          .arg(n2(b.stockWidth, 1), n2(b.stockHeight, 1))
                          .arg(job_.machine.toHtmlEscaped() + (job_.simulated ? QStringLiteral(" (simulada)") : QString()))
                          .arg(rows.join(QStringLiteral("<br>"))));

    // Estado de las mediciones
    QStringList hm, al;
    for (auto s : {board::MachiningSide::Top, board::MachiningSide::Bottom}) {
        const auto &sc = cal.side(s);
        std::string why;
        const bool usable = sc.heightMap.usable(&why, cal.allowSimulatedMaps);
        hm << (usable ? QStringLiteral("Cara %1: %2 × %3 puntos, desnivel %4 mm")
                            .arg(QString::fromUtf8(sideWord(s)))
                            .arg(sc.heightMap.nx)
                            .arg(sc.heightMap.ny)
                            .arg(n2(sc.heightMap.maxZ() - sc.heightMap.minZ(), 3))
               : sc.heightMap.measured()
                   ? QStringLiteral("Cara %1: <span style='color:#B3261E'>no se aplica: %2</span>")
                         .arg(QString::fromUtf8(sideWord(s)), QString::fromStdString(why).toHtmlEscaped())
                   : QStringLiteral("Cara %1: sin medir").arg(QString::fromUtf8(sideWord(s))));
        bool shared = false;
        const calib::Rigid2D *t = calib::alignmentFor(cal, s, &shared);
        al << (t ? QStringLiteral("Cara %1: giro %2°, desplazamiento %3 mm%4")
                       .arg(QString::fromUtf8(sideWord(s)), n2(t->angleDeg(), 3), n2(std::hypot(t->tx, t->ty), 3),
                            shared ? QStringLiteral(" (medido en la otra cara)") : QString())
                 : QStringLiteral("Cara %1: sin medir").arg(QString::fromUtf8(sideWord(s))));
    }
    hmState_->setText(QStringLiteral("<span style='color:gray'>%1</span>").arg(hm.join(QStringLiteral("<br>"))));
    alignState_->setText(cal.settings.align == calib::AlignMethod::None
                             ? QStringLiteral("<span style='color:gray'>El G-code se envía en la posición nominal.</span>")
                             : QStringLiteral("<span style='color:gray'>%1</span>").arg(al.join(QStringLiteral("<br>"))));

    // Avisos
    critical_ = 0;
    noticeTexts_.clear();
    QStringList html;
    if (job_.project) {
        cam::PostResult pr;
        pr.files = job_.files;
        for (const auto &n : calibrationNotices(pr, *model_)) {
            const QString t = QString::fromStdString(n.title), x = QString::fromStdString(n.text);
            if (n.level == calib::NoticeLevel::Critical) {
                ++critical_;
                html << QStringLiteral("<p style='margin:0 0 6px 0; color:#B3261E'><b>Crítico: %1.</b> %2</p>")
                            .arg(t.toHtmlEscaped(), x.toHtmlEscaped());
            } else if (n.level == calib::NoticeLevel::Warning) {
                html << QStringLiteral("<p style='margin:0 0 6px 0; color:#8A5A00'><b>Aviso: %1.</b> %2</p>")
                            .arg(t.toHtmlEscaped(), x.toHtmlEscaped());
            } else {
                html << QStringLiteral("<p style='margin:0 0 6px 0; color:gray'>%1. %2</p>").arg(t.toHtmlEscaped(), x.toHtmlEscaped());
            }
            noticeTexts_ << t + QStringLiteral(": ") + x;
        }
    }
    notices_->setText(html.isEmpty() ? QStringLiteral("<span style='color:gray'>Sin avisos.</span>") : html.join(QString()));
    // Las etiquetas con ajuste de línea no siempre piden su altura: se fija aquí
    const int w = std::max(440, notices_->width());
    notices_->setMinimumHeight(notices_->heightForWidth(w));
    hmState_->setMinimumHeight(hmState_->heightForWidth(w - 24));
    alignState_->setMinimumHeight(alignState_->heightForWidth(w - 24));
    risk_->setVisible(critical_ > 0);
    if (critical_ == 0)
        risk_->setChecked(false);
    updateSend();
}

void SendJobDialog::checkAll()
{
    for (auto *c : checks_)
        c->setChecked(true);
}

void SendJobDialog::acceptRisk(bool on)
{
    risk_->setChecked(on);
}

bool SendJobDialog::canSend() const
{
    for (auto *c : checks_)
        if (!c->isChecked())
            return false;
    return critical_ == 0 || risk_->isChecked();
}

void SendJobDialog::updateSend()
{
    int missing = 0;
    for (auto *c : checks_)
        missing += !c->isChecked();
    send_->setEnabled(canSend());
    if (missing)
        send_->setText(QStringLiteral("Enviar · faltan %1 comprobación(es)").arg(missing));
    else if (critical_ && !risk_->isChecked())
        send_->setText(QStringLiteral("Enviar · acepte el aviso crítico"));
    else
        send_->setText(job_.simulated ? QStringLiteral("Enviar (ensayo)") : QStringLiteral("Enviar"));
}

} // namespace adza::app
