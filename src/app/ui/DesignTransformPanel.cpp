// SPDX-License-Identifier: MIT
#include "DesignTransformPanel.h"

#include "services/ProjectModel.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <cmath>

namespace adza::app {

namespace {
double normalizeAngle(double a)
{
    a = std::fmod(a, 360.0);
    if (a > 180)
        a -= 360;
    if (a <= -180)
        a += 360;
    return a;
}
} // namespace

DesignTransformPanel::DesignTransformPanel(ProjectModel *model, QWidget *parent)
    : QGroupBox(QStringLiteral("Transformaciones del diseño"), parent), model_(model)
{
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(QStringLiteral(
        "<span style='color:gray'>Rotan o desplazan el diseño completo (todas las capas) sobre el material; el "
        "resultado se ve al momento en el visor. <b>No son operaciones de fabricación.</b></span>"));
    intro->setWordWrap(true);
    intro->hide();
    setToolTip(QStringLiteral("Rotan o desplazan el diseño completo sobre el material. No son operaciones de fabricación."));
    v->addWidget(intro);

    auto *rot = new QHBoxLayout;
    rotL_ = new QPushButton(QStringLiteral("⟲ 90°"));
    rotR_ = new QPushButton(QStringLiteral("⟳ 90°"));
    rot180_ = new QPushButton(QStringLiteral("180°"));
    rotL_->setToolTip(QStringLiteral("Girar 90° en sentido antihorario alrededor del centro del diseño"));
    rotR_->setToolTip(QStringLiteral("Girar 90° en sentido horario alrededor del centro del diseño"));
    rotL_->setObjectName(QStringLiteral("rotarIzquierda"));
    rot->addWidget(rotL_);
    rot->addWidget(rotR_);
    rot->addWidget(rot180_);
    v->addLayout(rot);

    auto *f = new QFormLayout;
    angle_ = new QDoubleSpinBox;
    angle_->setRange(-180, 180);
    angle_->setDecimals(2);
    angle_->setSuffix(QStringLiteral("°"));
    angle_->setKeyboardTracking(false);
    angle_->setToolTip(QStringLiteral("Ángulo de rotación (antihorario positivo)"));
    angle_->setObjectName(QStringLiteral("angulo"));
    dx_ = new QDoubleSpinBox;
    dy_ = new QDoubleSpinBox;
    for (auto *s : {dx_, dy_}) {
        s->setRange(-2000, 2000);
        s->setDecimals(3);
        s->setSuffix(QStringLiteral(" mm"));
        s->setKeyboardTracking(false);
    }
    auto *off = new QHBoxLayout;
    off->addWidget(dx_);
    off->addWidget(dy_);
    f->addRow(QStringLiteral("Rotación:"), angle_);
    f->addRow(QStringLiteral("Desplazamiento X / Y:"), off);
    v->addLayout(f);

    // Desplazamiento por pasos (se ve el resultado en el visor al instante)
    auto *nl = new QHBoxLayout;
    step_ = new QDoubleSpinBox;
    step_->setRange(0.01, 100);
    step_->setDecimals(2);
    step_->setValue(1.0);
    step_->setSuffix(QStringLiteral(" mm"));
    step_->setToolTip(QStringLiteral("Paso de los botones de desplazamiento"));
    nl->addWidget(new QLabel(QStringLiteral("Mover:")));
    struct N { const char *text; double x, y; const char *tip; };
    for (const N &n : {N{"←", -1, 0, "Mover a la izquierda (−X)"}, N{"→", 1, 0, "Mover a la derecha (+X)"},
                       N{"↑", 0, 1, "Mover hacia arriba (+Y)"}, N{"↓", 0, -1, "Mover hacia abajo (−Y)"}}) {
        auto *bn = new QPushButton(QString::fromUtf8(n.text));
        bn->setFixedWidth(34);
        bn->setToolTip(QString::fromUtf8(n.tip));
        const double x = n.x, y = n.y;
        connect(bn, &QPushButton::clicked, this, [this, x, y] { nudge(x * step_->value(), y * step_->value()); });
        nl->addWidget(bn);
        nudges_ << bn;
    }
    nl->addWidget(step_);
    nl->addStretch();
    v->addLayout(nl);

    auto *b = new QHBoxLayout;
    center_ = new QPushButton(QStringLiteral("Centrar en el material"));
    reset_ = new QPushButton(QStringLiteral("Restablecer"));
    center_->setObjectName(QStringLiteral("centrarEnMaterial"));
    b->addWidget(center_);
    b->addWidget(reset_);
    v->addLayout(b);

    lock_ = new QCheckBox(QStringLiteral("Bloquear la colocación (placa ya empezada)"));
    lock_->setObjectName(QStringLiteral("bloquearColocacion"));
    lock_->setToolTip(QStringLiteral(
        "Una vez mecanizada la primera operación, el diseño no debe moverse: cualquier corrección\n"
        "posterior se hace en Dispositivo → Calibración, midiendo la placa real con la sonda (registro)."));
    v->addWidget(lock_);
    state_ = new QLabel;
    state_->setWordWrap(true);
    state_->setTextFormat(Qt::RichText);
    v->addWidget(state_);

    connect(rotL_, &QPushButton::clicked, this, [this] { rotateBy(90); });
    connect(rotR_, &QPushButton::clicked, this, [this] { rotateBy(-90); });
    connect(rot180_, &QPushButton::clicked, this, [this] { rotateBy(180); });
    connect(center_, &QPushButton::clicked, this, &DesignTransformPanel::centerOnStock);
    connect(reset_, &QPushButton::clicked, this, &DesignTransformPanel::resetPlacement);
    for (auto *s : {angle_, dx_, dy_})
        connect(s, &QDoubleSpinBox::valueChanged, this, &DesignTransformPanel::applyFields);
    connect(lock_, &QCheckBox::toggled, this, [this](bool on) {
        if (loading_)
            return;
        auto p = model_->placement();
        p.locked = on;
        model_->setPlacement(p);
    });
    connect(model_, &ProjectModel::placementChanged, this, &DesignTransformPanel::populate);
    connect(model_, &ProjectModel::layersReset, this, &DesignTransformPanel::populate);
    populate();
}

void DesignTransformPanel::populate()
{
    loading_ = true;
    const auto &p = model_->placement();
    angle_->setValue(p.rotationDeg);
    dx_->setValue(p.offsetX);
    dy_->setValue(p.offsetY);
    lock_->setChecked(p.locked);
    const bool editable = !p.locked && model_->count() > 0;
    for (QWidget *w : std::initializer_list<QWidget *>{angle_, dx_, dy_, rotL_, rotR_, rot180_, center_, reset_, step_})
        w->setEnabled(editable);
    for (auto *bn : nudges_)
        bn->setEnabled(editable);
    loading_ = false;
    QString txt = p.isIdentity() ? QStringLiteral("Sin transformaciones: el diseño está en las coordenadas del archivo.")
                                 : QStringLiteral("Rotado %1° y desplazado (%2, %3) mm respecto al archivo.")
                                       .arg(p.rotationDeg, 0, 'f', 2)
                                       .arg(p.offsetX, 0, 'f', 3)
                                       .arg(p.offsetY, 0, 'f', 3);
    if (p.locked)
        txt += QStringLiteral("<br><b>Colocación bloqueada.</b> La alineación con la placa real se hará en "
                              "Calibración (registro con la sonda).");
    state_->setText(QStringLiteral("<span style='color:gray'>%1</span>").arg(txt));
}

void DesignTransformPanel::applyFields()
{
    if (loading_)
        return;
    auto p = model_->placement();
    if (!p.pivotSet) {
        const QPointF c = model_->unplacedDesignCenter();
        p.pivot = geo::Point(c.x(), c.y());
        p.pivotSet = true;
    }
    p.rotationDeg = angle_->value();
    p.offsetX = dx_->value();
    p.offsetY = dy_->value();
    model_->setPlacement(p);
}

void DesignTransformPanel::rotateBy(double deg)
{
    auto p = model_->placement();
    if (p.locked)
        return;
    if (!p.pivotSet) {
        const QPointF c = model_->unplacedDesignCenter();
        p.pivot = geo::Point(c.x(), c.y());
        p.pivotSet = true;
    }
    p.rotationDeg = normalizeAngle(p.rotationDeg + deg);
    model_->setPlacement(p);
}

void DesignTransformPanel::centerOnStock()
{
    const auto &b = model_->board();
    if (!b.stockDefined)
        return;
    auto p = model_->placement();
    const QPointF c = model_->designBounds().center();
    p.offsetX += b.stockOrigin.x + b.stockWidth / 2 - c.x();
    p.offsetY += b.stockOrigin.y + b.stockHeight / 2 - c.y();
    model_->setPlacement(p);
}

void DesignTransformPanel::nudge(double dx, double dy)
{
    auto p = model_->placement();
    if (p.locked || model_->count() == 0)
        return;
    p.offsetX += dx;
    p.offsetY += dy;
    model_->setPlacement(p);
}

void DesignTransformPanel::resetPlacement()
{
    auto p = model_->placement();
    if (p.locked)
        return;
    board::DesignPlacement fresh;
    fresh.pivot = p.pivot;
    fresh.pivotSet = p.pivotSet;
    model_->setPlacement(fresh);
}

} // namespace adza::app
