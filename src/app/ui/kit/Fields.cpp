// SPDX-License-Identifier: MIT
#include "Fields.h"

#include "ui/Icons.h"

#include <QButtonGroup>
#include <QDoubleSpinBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyle>
#include <QToolButton>

#include <cmath>

namespace adza::app {

// ---------------------------------------------------------------------------
FieldForm::FieldForm(QWidget *parent) : QWidget(parent), grid_(new QGridLayout(this))
{
    setObjectName(QStringLiteral("formularioCampos"));
    grid_->setContentsMargins(0, 0, 0, 0);
    grid_->setHorizontalSpacing(10);
    grid_->setVerticalSpacing(6);
    grid_->setColumnStretch(1, 1);
}

void FieldForm::addRow(const QString &label, QWidget *field, const QString &tip)
{
    auto *l = new QLabel(label, this);
    l->setObjectName(QStringLiteral("etiquetaCampo"));
    l->setBuddy(field);
    if (!tip.isEmpty()) {
        l->setToolTip(tip);
        if (field->toolTip().isEmpty())
            field->setToolTip(tip);
    }
    grid_->addWidget(l, rows_, 0, Qt::AlignLeft | Qt::AlignVCenter);
    grid_->addWidget(field, rows_, 1);
    ++rows_;
}

void FieldForm::addWide(QWidget *field)
{
    grid_->addWidget(field, rows_++, 0, 1, 2);
}

void FieldForm::addSeparator()
{
    auto *line = new QFrame(this);
    line->setObjectName(QStringLiteral("separadorCampos"));
    line->setFrameShape(QFrame::HLine);
    line->setFixedHeight(1);
    grid_->addWidget(line, rows_++, 0, 1, 2);
}

FieldForm *FieldForm::more()
{
    if (more_)
        return more_;
    moreButton_ = new QToolButton(this);
    moreButton_->setObjectName(QStringLiteral("botonMas"));
    moreButton_->setText(QStringLiteral("Más"));
    moreButton_->setCheckable(true);
    moreButton_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    moreButton_->setIcon(icons::icon(QStringLiteral("right")));
    moreButton_->setToolTip(QStringLiteral("Ajustes avanzados"));
    more_ = new FieldForm(this);
    more_->setVisible(false);
    grid_->addWidget(moreButton_, rows_++, 0, 1, 2, Qt::AlignLeft);
    grid_->addWidget(more_, rows_++, 0, 1, 2);
    connect(moreButton_, &QToolButton::toggled, this, &FieldForm::setMoreExpanded);
    return more_;
}

bool FieldForm::isMoreExpanded() const
{
    return more_ && moreButton_->isChecked();
}

void FieldForm::setMoreExpanded(bool on)
{
    if (!more_)
        return;
    if (moreButton_->isChecked() != on)
        moreButton_->setChecked(on);   // vuelve aquí por toggled
    more_->setVisible(on);
    moreButton_->setIcon(icons::icon(on ? QStringLiteral("chev") : QStringLiteral("right")));
}

// ---------------------------------------------------------------------------
ValueSpin::ValueSpin(QWidget *parent) : ValueSpin(0, 1e6, 3, QString(), parent) {}

ValueSpin::ValueSpin(double min, double max, int decimals, const QString &unit, QWidget *parent)
    : QWidget(parent), spin_(new QDoubleSpinBox(this)), restore_(new QToolButton(this))
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    spin_->setRange(min, max);
    spin_->setDecimals(decimals);
    setUnit(unit);
    spin_->setKeyboardTracking(false);
    h->addWidget(spin_, 1);
    restore_->setObjectName(QStringLiteral("restaurarValor"));
    restore_->setProperty("restaurar", true);
    restore_->setIcon(icons::icon(QStringLiteral("reset")));
    restore_->setAutoRaise(true);
    restore_->setVisible(false);
    h->addWidget(restore_);
    setFocusProxy(spin_);
    connect(spin_, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        refreshState();
        emit valueChanged(v);
    });
    connect(restore_, &QToolButton::clicked, this, &ValueSpin::restore);
}

double ValueSpin::value() const { return spin_->value(); }
void ValueSpin::setValue(double v) { spin_->setValue(v); }
void ValueSpin::setRange(double min, double max) { spin_->setRange(min, max); }
void ValueSpin::setDecimals(int d) { spin_->setDecimals(d); }

void ValueSpin::setUnit(const QString &unit)
{
    spin_->setSuffix(unit.isEmpty() ? QString() : QLatin1Char(' ') + unit);
}

void ValueSpin::setReference(std::optional<double> ref)
{
    ref_ = ref;
    refreshState();
}

bool ValueSpin::differsFromReference() const
{
    if (!ref_)
        return false;
    const double eps = 0.5 * std::pow(10.0, -spin_->decimals());
    return std::abs(spin_->value() - *ref_) > eps;
}

void ValueSpin::restore()
{
    if (ref_)
        spin_->setValue(*ref_);
}

void ValueSpin::refreshState()
{
    const bool differs = differsFromReference();
    if (spin_->property("valorDistinto").toBool() != differs) {
        spin_->setProperty("valorDistinto", differs);
        spin_->style()->unpolish(spin_);
        spin_->style()->polish(spin_);
    }
    restore_->setVisible(differs);
    if (differs)
        restore_->setToolTip(QStringLiteral("Volver a %1").arg(spin_->textFromValue(*ref_) + spin_->suffix()));
}

// ---------------------------------------------------------------------------
IconToggle::IconToggle(QWidget *parent) : QWidget(parent), group_(new QButtonGroup(this))
{
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(2);
    group_->setExclusive(true);
    connect(group_, &QButtonGroup::idClicked, this, [this](int i) {
        if (i >= 0 && i < ids_.size())
            emit currentChanged(ids_[i]);
    });
}

void IconToggle::addOption(const QString &id, const QString &icon, const QString &tip)
{
    auto *b = new QToolButton(this);
    b->setObjectName(QStringLiteral("opcion_") + id);
    b->setProperty("conmutadorIcono", true);
    b->setCheckable(true);
    b->setIcon(icons::icon(icon));
    b->setIconSize(QSize(20, 20));
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    group_->addButton(b, static_cast<int>(ids_.size()));
    ids_ << id;
    static_cast<QHBoxLayout *>(layout())->addWidget(b);
    if (ids_.size() == 1)
        b->setChecked(true);
}

QString IconToggle::current() const
{
    const int i = group_->checkedId();
    return i >= 0 && i < ids_.size() ? ids_[i] : QString();
}

void IconToggle::setCurrent(const QString &id)
{
    const int i = static_cast<int>(ids_.indexOf(id));
    if (i < 0 || i == group_->checkedId())
        return;
    group_->button(i)->setChecked(true);
    emit currentChanged(id);
}

int IconToggle::count() const
{
    return static_cast<int>(ids_.size());
}

} // namespace adza::app
