// SPDX-License-Identifier: MIT
// Configuración del movimiento con el teclado: una tecla por dirección
// (X+, X−, Y+, Y−, Z+, Z−) y los avances. Mantener pulsada = mover; soltar = parar.
#pragma once

#include "services/JogController.h"

#include <QDialog>

class QCheckBox;
class QDoubleSpinBox;
class QKeySequenceEdit;
class QLabel;

namespace adza::app {

class JogKeysDialog : public QDialog {
    Q_OBJECT
public:
    JogKeysDialog(const JogKeys &keys, double maxFeedXY, double maxFeedZ, QWidget *parent = nullptr);
    JogKeys keys() const;
    void setKey(int axis, int key);
    /// Comprueba que no falte ni se repita ninguna tecla. Vacío si todo está bien.
    QString validationError() const;
    /// Nombre legible de una tecla («Flecha arriba», «Av Pág»…).
    static QString keyName(int key);

private:
    void restoreDefaults();
    void validate();
    QKeySequenceEdit *edit_[JogKeys::Count];
    QDoubleSpinBox *feedXY_, *feedZ_;
    QCheckBox *shift_;
    QLabel *error_;
    class QPushButton *ok_;
};

} // namespace adza::app
