// SPDX-License-Identifier: MIT
#include "CncPage.h"

#include "SafetyDialogs.h"
#include "services/ProjectModel.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QRadioButton>
#include <QStyle>
#include <QVBoxLayout>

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

CncPage::CncPage(ProjectModel *model, QWidget *parent) : QWidget(parent), model_(model)
{
    auto *v = new QVBoxLayout(this);
    auto *conn = new QGroupBox(QStringLiteral("Conexión con la máquina (Etapa G)"));
    auto *cl = new QVBoxLayout(conn);
    cl->addWidget(label(QStringLiteral(
        "Conexión serie con GRBL 1.1, estado, movimientos manuales y envío supervisado del G-code llegan en la "
        "<b>Etapa G</b>. Mientras tanto, exporte el G-code (ya corregido con lo que active aquí) y envíelo con su "
        "programa habitual.<br><b>Seguridad:</b> una parada por software nunca sustituye al paro de emergencia físico.")));
    v->addWidget(conn);

    auto *corr = new QGroupBox(QStringLiteral("Correcciones de la placa real (se aplican al G-code final)"));
    auto *f = new QVBoxLayout(corr);
    heightMap_ = new QCheckBox(QStringLiteral("Aplicar el mapa de alturas (corrige la Z punto a punto)"));
    heightMap_->setObjectName(QStringLiteral("activarMapa"));
    f->addWidget(heightMap_);
    hmState_ = label(QString());
    hmState_->setContentsMargins(22, 0, 0, 6);
    f->addWidget(hmState_);
    f->addWidget(label(QStringLiteral("<b>Alineación con la placa real</b> (giro y desplazamiento en X Y):")));
    none_ = new QRadioButton(QStringLiteral("Sin alineación (el G-code tal cual respecto al cero X Y)"));
    fid_ = new QRadioButton(QStringLiteral("Por agujeros fiduciales"));
    edges_ = new QRadioButton(QStringLiteral("Por los bordes de la placa"));
    none_->setObjectName(QStringLiteral("alinNinguna"));
    fid_->setObjectName(QStringLiteral("alinFiduciales"));
    edges_->setObjectName(QStringLiteral("alinBordes"));
    auto *grp = new QButtonGroup(this);
    for (auto *r : {none_, fid_, edges_}) {
        grp->addButton(r);
        r->setContentsMargins(22, 0, 0, 0);
        f->addWidget(r);
    }
    alignState_ = label(QString());
    alignState_->setContentsMargins(22, 0, 0, 6);
    f->addWidget(alignState_);
    auto *fl = new QFormLayout;
    segment_ = new QDoubleSpinBox;
    segment_->setRange(0.2, 10);
    segment_->setDecimals(1);
    segment_->setSuffix(QStringLiteral(" mm"));
    segment_->setValue(1.0);
    segment_->setToolTip(QStringLiteral("Con el mapa de alturas, los tramos de corte se dividen para seguir la superficie"));
    fl->addRow(QStringLiteral("Tramos de corte de como mucho:"), segment_);
    f->addLayout(fl);
    v->addWidget(corr);

    auto *nb = new QGroupBox(QStringLiteral("Avisos"));
    auto *nl = new QVBoxLayout(nb);
    notices_ = new QListWidget;
    notices_->setObjectName(QStringLiteral("avisosCnc"));
    notices_->setWordWrap(true);
    nl->addWidget(notices_);
    auto *row = new QHBoxLayout;
    auto *exp = new QPushButton(QStringLiteral("Exportar G-code con correcciones…"));
    exp->setObjectName(QStringLiteral("exportarCorregido"));
    connect(exp, &QPushButton::clicked, this, &CncPage::exportRequested);
    row->addStretch();
    row->addWidget(exp);
    nl->addLayout(row);
    v->addWidget(nb, 1);

    connect(heightMap_, &QCheckBox::toggled, this, [this](bool on) {
        if (updating_)
            return;
        store();
        if (on) {
            // Activado sin medir: el resultado puede ser inadecuado
            for (const auto &n : currentNotices())
                if (n.title.find("Mapa de alturas sin calcular") != std::string::npos) {
                    popup::warning(this, QString::fromStdString(n.title), QString::fromStdString(n.text));
                    break;
                }
        } else {
            // Advertencia crítica: «Cancelar» lo deja activado
            for (const auto &n : currentNotices())
                if (n.level == calib::NoticeLevel::Critical
                    && !popup::critical(this, QStringLiteral("⚠ ") + QString::fromStdString(n.title),
                                        QString::fromStdString(n.text) + QStringLiteral("\n\n¿Desactivarlo de todos modos?"))) {
                    heightMap_->setChecked(true);
                    break;
                }
        }
    });
    connect(grp, &QButtonGroup::buttonToggled, this, [this](QAbstractButton *, bool checked) {
        if (!updating_ && checked)
            store();
    });
    connect(segment_, &QDoubleSpinBox::valueChanged, this, [this] {
        if (!updating_)
            store();
    });
    connect(model_, &ProjectModel::calibrationChanged, this, &CncPage::refresh);
    connect(model_, &ProjectModel::operationsChanged, this, &CncPage::refresh);
    connect(model_, &ProjectModel::boardChanged, this, &CncPage::refresh);
    refresh();
}

void CncPage::setHeightMapEnabled(bool on)
{
    heightMap_->setChecked(on);
}

void CncPage::setAlignMethod(calib::AlignMethod m)
{
    (m == calib::AlignMethod::Fiducials ? fid_ : m == calib::AlignMethod::Edges ? edges_ : none_)->setChecked(true);
}

void CncPage::store()
{
    calib::CorrectionSettings s;
    s.heightMap = heightMap_->isChecked();
    s.align = fid_->isChecked() ? calib::AlignMethod::Fiducials : edges_->isChecked() ? calib::AlignMethod::Edges : calib::AlignMethod::None;
    s.segmentLength = segment_->value();
    updating_ = true;
    model_->setCorrectionSettings(s);
    updating_ = false;
    refresh();
}

std::vector<calib::Notice> CncPage::currentNotices() const
{
    // Caras que usa la secuencia (sin zona de corte: eso se comprueba al exportar)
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

void CncPage::refresh()
{
    if (updating_)
        return;
    updating_ = true;
    const auto &c = model_->calibration();
    heightMap_->setChecked(c.settings.heightMap);
    setAlignMethod(c.settings.align);
    segment_->setValue(c.settings.segmentLength);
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
        QString fs = sc.fiducialFit.ok ? QStringLiteral("fiduciales %1° (error máx. %2 mm)")
                                             .arg(num(sc.fiducialFit.t.angleDeg(), 3), num(sc.fiducialFit.maxResidual))
                                       : QStringLiteral("fiduciales sin medir");
        QString es = sc.edges.measured ? QStringLiteral("bordes %1°").arg(num(sc.edges.angleDeg, 3)) : QStringLiteral("bordes sin medir");
        al << QStringLiteral("cara %1: %2; %3").arg(QString::fromUtf8(sideName(s)), fs, es);
    }
    hmState_->setText(QStringLiteral("<span style='color:#555'>%1</span>").arg(hm.join(QStringLiteral("<br>"))));
    alignState_->setText(QStringLiteral("<span style='color:#555'>%1</span>").arg(al.join(QStringLiteral("<br>"))));
    notices_->clear();
    for (const auto &n : currentNotices()) {
        auto *it = new QListWidgetItem(QStringLiteral("%1\n%2").arg(QString::fromStdString(n.title), QString::fromStdString(n.text)));
        const auto icon = n.level == calib::NoticeLevel::Critical ? QStyle::SP_MessageBoxCritical
                          : n.level == calib::NoticeLevel::Warning ? QStyle::SP_MessageBoxWarning
                                                                   : QStyle::SP_MessageBoxInformation;
        it->setIcon(style()->standardIcon(icon));
        if (n.level == calib::NoticeLevel::Critical)
            it->setForeground(QColor(192, 57, 43));
        notices_->addItem(it);
    }
    updating_ = false;
}

} // namespace adza::app
