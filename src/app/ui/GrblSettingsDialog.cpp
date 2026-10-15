// SPDX-License-Identifier: MIT
#include "GrblSettingsDialog.h"

#include "SafetyDialogs.h"
#include "Theme.h"
#include "grbl/GrblProtocol.h"
#include "services/GrblLink.h"

#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

namespace {

QString fmt(double v)
{
    QString s = QString::number(v, 'f', 3);
    while (s.contains(QLatin1Char('.')) && (s.endsWith(QLatin1Char('0')) || s.endsWith(QLatin1Char('.'))))
        s.chop(1);
    return s;
}

/// Valor equivalente del perfil para el ajuste (NaN si no hay).
double profileValue(const machine::MachineProfile &p, int id)
{
    switch (id) {
    case 11: return p.junctionDeviation;
    case 22: return p.homingAvailable ? 1 : 0;
    case 30: return p.spindleMaxRpm;
    case 31: return p.spindleMinRpm;
    case 110:
    case 111: return p.maxFeedXY;
    case 112: return p.maxFeedZ;
    case 120:
    case 121: return p.accelXY;
    case 122: return p.accelZ;
    case 130: return p.travelX;
    case 131: return p.travelY;
    case 132: return p.travelZ;
    default: return std::nan("");
    }
}

} // namespace

GrblSettingsDialog::GrblSettingsDialog(GrblMachineLink *link, const machine::MachineProfile &profile, QWidget *parent)
    : QDialog(parent), link_(link), profile_(profile)
{
    setWindowTitle(QStringLiteral("Ajustes de GRBL ($$)"));
    resize(760, 620);
    auto *v = new QVBoxLayout(this);
    info_ = new QLabel;
    info_->setWordWrap(true);
    info_->setTextFormat(Qt::RichText);
    v->addWidget(info_);
    table_ = new QTableWidget(0, 5);
    table_->setObjectName(QStringLiteral("tablaAjustesGrbl"));
    table_->setHorizontalHeaderLabels({QStringLiteral("Ajuste"), QStringLiteral("Descripción"), QStringLiteral("Valor"),
                                       QStringLiteral("Unidad"), QStringLiteral("Perfil")});
    table_->verticalHeader()->setVisible(false);
    table_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    for (int c : {0, 2, 3, 4})
        table_->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    table_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed
                            | QAbstractItemView::AnyKeyPressed);
    v->addWidget(table_, 1);
    auto *row = new QHBoxLayout;
    auto *bReload = new QPushButton(QStringLiteral("Releer"));
    auto *bWrite = new QPushButton(QStringLiteral("Escribir los cambios…"));
    bWrite->setObjectName(QStringLiteral("escribirAjustes"));
    theme::setRole(bWrite, theme::Role::Primary);
    auto *bProfile = new QPushButton(QStringLiteral("Copiar al perfil"));
    bProfile->setToolTip(QStringLiteral("Copia al perfil de máquina las velocidades, aceleraciones, recorridos y husillo de "
                                        "GRBL (los usa la estimación de tiempos)"));
    row->addWidget(bReload);
    row->addWidget(bProfile);
    row->addStretch();
    row->addWidget(bWrite);
    v->addLayout(row);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Close);
    v->addWidget(box);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bReload, &QPushButton::clicked, this, &GrblSettingsDialog::reload);
    connect(bWrite, &QPushButton::clicked, this, &GrblSettingsDialog::writeChanges);
    connect(bProfile, &QPushButton::clicked, this, [this] {
        if (popup::question(this, QStringLiteral("Copiar al perfil"),
                            QStringLiteral("¿Copiar las velocidades, aceleraciones, recorridos y husillo de GRBL al perfil "
                                           "«%1»?")
                                .arg(QString::fromStdString(profile_.name)),
                            true)) {
            profile_ = profileFromMachine();
            emit profileUpdateRequested(profile_);
            fill();
        }
    });
    connect(table_, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
        if (filling_ || it->column() != 2)
            return;
        bool ok = false;
        const double val = it->text().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
        const int id = table_->item(it->row(), 0)->data(Qt::UserRole).toInt();
        const double cur = link_->settings().count(id) ? link_->settings().at(id) : std::nan("");
        QFont f = it->font();
        f.setBold(ok && std::fabs(val - cur) > 1e-9);
        filling_ = true;
        it->setFont(f);
        it->setForeground(ok ? QBrush() : QBrush(QColor(192, 57, 43)));
        filling_ = false;
    });
    fill();
}

int GrblSettingsDialog::rowOf(int id) const
{
    for (int r = 0; r < table_->rowCount(); ++r)
        if (table_->item(r, 0)->data(Qt::UserRole).toInt() == id)
            return r;
    return -1;
}

void GrblSettingsDialog::fill()
{
    filling_ = true;
    const auto &st = link_->settings();
    table_->setRowCount(0);
    int mismatches = 0;
    for (const auto &[id, value] : st) {
        const int r = table_->rowCount();
        table_->insertRow(r);
        const auto info = grbl::settingInfo(id);
        auto *k = new QTableWidgetItem(QStringLiteral("$%1").arg(id));
        k->setData(Qt::UserRole, id);
        k->setFlags(k->flags() & ~Qt::ItemIsEditable);
        auto *d = new QTableWidgetItem(info.id >= 0 ? QString::fromUtf8(info.name) : QStringLiteral("(no documentado)"));
        d->setFlags(d->flags() & ~Qt::ItemIsEditable);
        auto *val = new QTableWidgetItem(fmt(value));
        auto *u = new QTableWidgetItem(QString::fromUtf8(info.unit));
        u->setFlags(u->flags() & ~Qt::ItemIsEditable);
        const double pv = profileValue(profile_, id);
        auto *p = new QTableWidgetItem(std::isnan(pv) ? QString() : fmt(pv));
        p->setFlags(p->flags() & ~Qt::ItemIsEditable);
        if (!std::isnan(pv) && std::fabs(pv - value) > std::max(0.5, std::fabs(pv) * 0.02)) {
            p->setForeground(QColor(185, 119, 14));
            p->setToolTip(QStringLiteral("El perfil de máquina no coincide con GRBL"));
            ++mismatches;
        }
        table_->setItem(r, 0, k);
        table_->setItem(r, 1, d);
        table_->setItem(r, 2, val);
        table_->setItem(r, 3, u);
        table_->setItem(r, 4, p);
    }
    filling_ = false;
    info_->setText(QStringLiteral("<b>%1</b> · %2 ajustes. Doble clic en un valor para cambiarlo; se escriben con «Escribir los "
                                  "cambios». %3<br><span style='color:#c0392b'>Cambie solo lo que conozca: pasos por mm, "
                                  "direcciones o finales de carrera mal puestos pueden hacer chocar la máquina.</span>")
                       .arg(link_->name().toHtmlEscaped())
                       .arg(st.size())
                       .arg(mismatches ? QStringLiteral("<span style='color:#b9770e'>%1 valor(es) del perfil no coinciden "
                                                        "(columna Perfil).</span>")
                                             .arg(mismatches)
                                       : QString()));
}

bool GrblSettingsDialog::reload()
{
    const bool ok = link_->readSettings();
    fill();
    return ok;
}

void GrblSettingsDialog::setPendingValue(int id, double value)
{
    const int r = rowOf(id);
    if (r >= 0)
        table_->item(r, 2)->setText(fmt(value));
}

QList<int> GrblSettingsDialog::pendingChanges() const
{
    QList<int> out;
    for (int r = 0; r < table_->rowCount(); ++r) {
        const int id = table_->item(r, 0)->data(Qt::UserRole).toInt();
        bool ok = false;
        const double v = table_->item(r, 2)->text().replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok);
        if (ok && link_->settings().count(id) && std::fabs(v - link_->settings().at(id)) > 1e-9)
            out << id;
    }
    return out;
}

int GrblSettingsDialog::writeChanges()
{
    const QList<int> ids = pendingChanges();
    if (ids.isEmpty()) {
        popup::info(this, QStringLiteral("Ajustes de GRBL"), QStringLiteral("No hay cambios."));
        return 0;
    }
    QStringList lines;
    for (int id : ids)
        lines << QStringLiteral("$%1: %2 → %3")
                     .arg(id)
                     .arg(fmt(link_->settings().at(id)), table_->item(rowOf(id), 2)->text());
    if (!popup::question(this, QStringLiteral("Escribir en GRBL"),
                         QStringLiteral("Se escribirán en la EEPROM de la máquina:\n\n%1\n\n¿Continuar?").arg(lines.join('\n')),
                         false, 1))
        return 0;
    int written = 0;
    QStringList errors;
    for (int id : ids) {
        const double v = table_->item(rowOf(id), 2)->text().replace(QLatin1Char(','), QLatin1Char('.')).toDouble();
        QString err;
        if (link_->writeSetting(id, v, &err))
            ++written;
        else
            errors << QStringLiteral("$%1: %2").arg(id).arg(err);
    }
    reload();
    if (!errors.isEmpty())
        popup::warning(this, QStringLiteral("Ajustes de GRBL"), errors.join('\n'));
    return written;
}

machine::MachineProfile GrblSettingsDialog::profileFromMachine() const
{
    auto p = profile_;
    const auto &s = link_->settings();
    auto get = [&](int id, double def) { return s.count(id) ? s.at(id) : def; };
    p.maxFeedXY = std::min(get(110, p.maxFeedXY), get(111, p.maxFeedXY));
    p.maxFeedZ = get(112, p.maxFeedZ);
    p.accelXY = std::min(get(120, p.accelXY), get(121, p.accelXY));
    p.accelZ = get(122, p.accelZ);
    p.travelX = get(130, p.travelX);
    p.travelY = get(131, p.travelY);
    p.travelZ = get(132, p.travelZ);
    p.spindleMaxRpm = get(30, p.spindleMaxRpm);
    p.spindleMinRpm = get(31, p.spindleMinRpm);
    p.junctionDeviation = get(11, p.junctionDeviation);
    p.homingAvailable = get(22, p.homingAvailable ? 1 : 0) > 0.5;
    return p;
}

} // namespace adza::app
