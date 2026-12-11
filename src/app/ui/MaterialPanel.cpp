// SPDX-License-Identifier: MIT
#include "MaterialPanel.h"

#include "services/ProjectModel.h"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

namespace adza::app {

using namespace adza::board;

namespace {
QDoubleSpinBox *spin(double min, double max, int dec, const QString &suffix)
{
    auto *s = new QDoubleSpinBox;
    s->setRange(min, max);
    s->setDecimals(dec);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

QString probeText(MaterialType t)
{
    switch (t) {
    case MaterialType::Metal:
        return QStringLiteral("Sonda: de continuidad (la fresa cierra el circuito con el metal) o sonda 3D.");
    case MaterialType::Wood:
        return QStringLiteral("Sonda: solo la sonda 3D (la madera no conduce).");
    case MaterialType::Plastic:
        return QStringLiteral("Sonda: solo la sonda 3D (el plástico no conduce).");
    case MaterialType::Other:
        break;
    }
    return QStringLiteral("Sonda: solo la sonda 3D (se da por hecho que el material no conduce).");
}
} // namespace

MaterialPanel::MaterialPanel(ProjectModel *model, QWidget *parent)
    : QGroupBox(QStringLiteral("Material base"), parent), model_(model)
{
    setObjectName(QStringLiteral("panelMaterial"));
    auto *v = new QVBoxLayout(this);
    auto *f = new QFormLayout;
    v->addLayout(f);

    type_ = new QComboBox;
    type_->setObjectName(QStringLiteral("tipoMaterial"));
    for (MaterialType t : {MaterialType::Wood, MaterialType::Metal, MaterialType::Plastic, MaterialType::Other})
        type_->addItem(QString::fromUtf8(materialTypeName(t)), static_cast<int>(t));
    type_->setToolTip(QStringLiteral("El tipo decide qué sondas se pueden usar y el color de la simulación."));
    width_ = spin(1, 5000, 2, QStringLiteral(" mm"));
    width_->setObjectName(QStringLiteral("anchoMaterialBase"));
    height_ = spin(1, 5000, 2, QStringLiteral(" mm"));
    height_->setObjectName(QStringLiteral("largoMaterialBase"));
    thickness_ = spin(0.1, 500, 2, QStringLiteral(" mm"));
    thickness_->setObjectName(QStringLiteral("alturaMaterialBase"));
    thickness_->setToolTip(QStringLiteral("Altura del material: ocupa de Z = 0 (superficie) a Z = −altura.\n"
                                          "Un corte más hondo atraviesa el material y puede tocar la mesa."));

    f->addRow(QStringLiteral("Tipo:"), type_);
    auto *size = new QHBoxLayout;
    size->addWidget(width_);
    size->addWidget(new QLabel(QStringLiteral("×")));
    size->addWidget(height_);
    f->addRow(QStringLiteral("Tamaño (X × Y):"), size);
    f->addRow(QStringLiteral("Altura (Z):"), thickness_);

    auto *zinfo = new QLabel(QStringLiteral(
        "<span style='color:gray'>Origen de trabajo: X0 Y0 en la esquina inferior izquierda del material; "
        "Z = 0 en su superficie superior.</span>"));
    zinfo->setWordWrap(true);
    zinfo->hide();
    setToolTip(QStringLiteral("Origen de trabajo: X0 Y0 en la esquina inferior izquierda del material; Z = 0 en su superficie superior."));
    v->addWidget(zinfo);
    probes_ = new QLabel;
    probes_->setObjectName(QStringLiteral("sondasMaterial"));
    probes_->setWordWrap(true);
    v->addWidget(probes_);
    validation_ = new QLabel;
    validation_->setWordWrap(true);
    validation_->setTextFormat(Qt::RichText);
    validation_->setObjectName(QStringLiteral("validacionMaterial"));
    v->addWidget(validation_);

    connect(type_, &QComboBox::activated, this, &MaterialPanel::apply);
    for (auto *s : {width_, height_, thickness_})
        connect(s, &QDoubleSpinBox::valueChanged, this, &MaterialPanel::apply);
    connect(model_, &ProjectModel::materialChanged, this, &MaterialPanel::populate);
    populate();
}

void MaterialPanel::setMachine(const machine::MachineProfile &m)
{
    machine_ = m;
    hasMachine_ = true;
    validateNow();
}

void MaterialPanel::populate()
{
    loading_ = true;
    const auto &m = model_->material();
    type_->setCurrentIndex(type_->findData(static_cast<int>(m.type)));
    width_->setValue(m.width);
    height_->setValue(m.height);
    thickness_->setValue(m.thickness);
    probes_->setText(probeText(m.type));
    loading_ = false;
    validateNow();
}

void MaterialPanel::apply()
{
    if (loading_)
        return;
    WorkMaterial m = model_->material();
    m.type = static_cast<MaterialType>(type_->currentData().toInt());
    m.width = width_->value();
    m.height = height_->value();
    m.thickness = thickness_->value();
    model_->setMaterial(m);
}

void MaterialPanel::validateNow()
{
    const auto d = validate(model_->material(), hasMachine_ ? &machine_ : nullptr);
    QStringList rows;
    for (const auto &x : d) {
        const QString c = x.severity == Severity::Error ? "#c0392b" : x.severity == Severity::Warning ? "#b9770e" : "gray";
        rows << QStringLiteral("<span style='color:%1'>%2</span>").arg(c, QString::fromStdString(x.message).toHtmlEscaped());
    }
    validation_->setText(rows.isEmpty() ? QStringLiteral("<span style='color:#1e8449'>El material cabe en la máquina.</span>")
                                        : rows.join("<br>"));
}

} // namespace adza::app
