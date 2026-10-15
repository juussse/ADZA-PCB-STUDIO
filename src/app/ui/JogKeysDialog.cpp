// SPDX-License-Identifier: MIT
#include "JogKeysDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QPushButton>
#include <QSet>
#include <QVBoxLayout>

namespace adza::app {

namespace {
const char *kWhat[] = {"derecha", "izquierda", "atrás (alejándose)", "adelante (hacia usted)", "subir", "bajar"};
}

QString JogKeysDialog::keyName(int key)
{
    switch (key) {
    case Qt::Key_Up: return QStringLiteral("Flecha arriba");
    case Qt::Key_Down: return QStringLiteral("Flecha abajo");
    case Qt::Key_Left: return QStringLiteral("Flecha izquierda");
    case Qt::Key_Right: return QStringLiteral("Flecha derecha");
    case Qt::Key_PageUp: return QStringLiteral("Re Pág");
    case Qt::Key_PageDown: return QStringLiteral("Av Pág");
    case 0: return QStringLiteral("(ninguna)");
    default: break;
    }
    return QKeySequence(key).toString(QKeySequence::NativeText);
}

JogKeysDialog::JogKeysDialog(const JogKeys &keys, double maxFeedXY, double maxFeedZ, QWidget *parent) : QDialog(parent)
{
    setWindowTitle(QStringLiteral("Teclas de movimiento"));
    auto *v = new QVBoxLayout(this);
    auto *intro = new QLabel(QStringLiteral(
        "Con la opción <b>Teclado</b> activada en Dispositivo → Mover, la máquina se mueve <b>mientras mantiene "
        "pulsada</b> la tecla y <b>se detiene al soltarla</b>. Haga clic en un campo y pulse la tecla que quiera."));
    intro->setWordWrap(true);
    v->addWidget(intro);

    auto *gKeys = new QGroupBox(QStringLiteral("Teclas"));
    auto *g = new QGridLayout(gKeys);
    for (int a = 0; a < JogKeys::Count; ++a) {
        auto *name = new QLabel(QStringLiteral("<b>%1</b>").arg(JogKeys::axisName(a)));
        auto *what = new QLabel(QString::fromUtf8(kWhat[a]));
        what->setObjectName(QStringLiteral("textoSecundario"));
        edit_[a] = new QKeySequenceEdit;
        edit_[a]->setObjectName(QStringLiteral("tecla_%1").arg(a));
        edit_[a]->setMaximumSequenceLength(1);
        edit_[a]->setKeySequence(QKeySequence(keys.keys[a]));
        g->addWidget(name, a, 0);
        g->addWidget(what, a, 1);
        g->addWidget(edit_[a], a, 2);
        connect(edit_[a], &QKeySequenceEdit::keySequenceChanged, this, &JogKeysDialog::validate);
    }
    g->setColumnStretch(2, 1);
    v->addWidget(gKeys);

    // El avance es el «Avance manual» de Dispositivo → Estado (el mismo para los botones y el teclado)
    auto *gFeed = new QGroupBox(QStringLiteral("Velocidad"));
    auto *f = new QFormLayout(gFeed);
    feedXY_ = new QDoubleSpinBox;
    feedXY_->setObjectName(QStringLiteral("avanceTecladoXY"));
    feedXY_->setRange(10, std::max(10.0, maxFeedXY));
    feedXY_->setDecimals(0);
    feedXY_->setSuffix(QStringLiteral(" mm/min"));
    feedXY_->setValue(std::min(keys.feedXY, feedXY_->maximum()));
    feedZ_ = new QDoubleSpinBox;
    feedZ_->setObjectName(QStringLiteral("avanceTecladoZ"));
    feedZ_->setRange(10, std::max(10.0, maxFeedZ));
    feedZ_->setDecimals(0);
    feedZ_->setSuffix(QStringLiteral(" mm/min"));
    feedZ_->setValue(std::min(keys.feedZ, feedZ_->maximum()));
    shift_ = new QCheckBox(QStringLiteral("Con Mayús pulsada, al 25 % (para acercarse con precisión)"));
    shift_->setChecked(keys.shiftSlow);
    feedXY_->setParent(this);
    feedZ_->setParent(this);
    feedXY_->hide();
    feedZ_->hide();
    auto *feedNote = new QLabel(QStringLiteral("Se mueve al «Avance manual» de la sección Estado (Z, como mucho a su máximo)."));
    feedNote->setWordWrap(true);
    feedNote->setObjectName(QStringLiteral("textoSecundario"));
    f->addRow(feedNote);
    f->addRow(shift_);
    v->addWidget(gFeed);

    error_ = new QLabel;
    error_->setStyleSheet(QStringLiteral("color:#c0392b;"));
    error_->setWordWrap(true);
    v->addWidget(error_);

    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel | QDialogButtonBox::RestoreDefaults);
    ok_ = box->button(QDialogButtonBox::Ok);
    box->button(QDialogButtonBox::RestoreDefaults)->setText(QStringLiteral("Teclas por defecto"));
    box->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("Cancelar"));
    v->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(box->button(QDialogButtonBox::RestoreDefaults), &QPushButton::clicked, this, &JogKeysDialog::restoreDefaults);
    validate();
}

void JogKeysDialog::setKey(int axis, int key)
{
    if (axis >= 0 && axis < JogKeys::Count)
        edit_[axis]->setKeySequence(QKeySequence(key));
}

JogKeys JogKeysDialog::keys() const
{
    JogKeys k;
    for (int a = 0; a < JogKeys::Count; ++a) {
        const QKeySequence s = edit_[a]->keySequence();
        k.keys[a] = s.isEmpty() ? 0 : static_cast<int>(s[0].key());   // sin modificadores
    }
    k.feedXY = feedXY_->value();
    k.feedZ = feedZ_->value();
    k.shiftSlow = shift_->isChecked();
    return k;
}

QString JogKeysDialog::validationError() const
{
    const JogKeys k = keys();
    QSet<int> seen;
    for (int a = 0; a < JogKeys::Count; ++a) {
        if (k.keys[a] == 0)
            return QStringLiteral("Falta la tecla de %1.").arg(JogKeys::axisName(a));
        if (k.keys[a] == Qt::Key_Shift || k.keys[a] == Qt::Key_Control || k.keys[a] == Qt::Key_Alt
            || k.keys[a] == Qt::Key_Meta || k.keys[a] == Qt::Key_Escape)
            return QStringLiteral("La tecla de %1 no puede ser Mayús, Ctrl, Alt ni Esc.").arg(JogKeys::axisName(a));
        if (seen.contains(k.keys[a]))
            return QStringLiteral("La tecla «%1» está repetida.").arg(keyName(k.keys[a]));
        seen.insert(k.keys[a]);
    }
    return {};
}

void JogKeysDialog::validate()
{
    const QString e = validationError();
    error_->setText(e);
    ok_->setEnabled(e.isEmpty());
}

void JogKeysDialog::restoreDefaults()
{
    const JogKeys d;
    for (int a = 0; a < JogKeys::Count; ++a)
        edit_[a]->setKeySequence(QKeySequence(d.keys[a]));
    shift_->setChecked(d.shiftSlow);
    validate();
}

} // namespace adza::app
