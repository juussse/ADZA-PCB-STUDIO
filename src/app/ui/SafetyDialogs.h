// SPDX-License-Identifier: MIT
// Ventanas emergentes de seguridad. Todos los avisos que exigen una acción
// del operador (zona de trabajo, cambio de herramienta, láser…) se muestran
// en ventanas modales, nunca solo como texto en un panel.
#pragma once

#include "calib/Calibration.h"
#include "cam/GrblPost.h"

#include <QDialog>
#include <QString>

#include <vector>

class QCheckBox;
class QPushButton;

namespace adza::app {

/// Comprobaciones antes de enviar (o ensayar) un archivo de G-code. El botón
/// de inicio solo se activa cuando todas están marcadas.
class SafetyChecklistDialog : public QDialog {
    Q_OBJECT
public:
    /// `file`: archivo que se va a ejecutar; `rehearsal`: ensayo en la simulación.
    SafetyChecklistDialog(const cam::GcodeFile &file, bool laser, bool rehearsal, QWidget *parent = nullptr);
    /// Marca todas las casillas (pruebas automáticas).
    void checkAll();
    bool allChecked() const;

private:
    void update();
    std::vector<QCheckBox *> checks_;
    QPushButton *start_;
};

/// Popups de uso común. En las pruebas automáticas (sin operador) se pueden
/// desactivar con setAutomaticAnswers(true): entonces devuelven la respuesta
/// por defecto sin mostrarse y se registran en lastMessages().
namespace popup {
void setAutomaticAnswers(bool on);
bool automaticAnswers();
QStringList &lastMessages();
void info(QWidget *parent, const QString &title, const QString &text);
void warning(QWidget *parent, const QString &title, const QString &text);
/// Pregunta Sí/No. `defaultYes` es el botón por defecto; `autoAnswer` la
/// respuesta en modo automático (-1 = la del botón por defecto).
bool question(QWidget *parent, const QString &title, const QString &text, bool defaultYes = false, int autoAnswer = -1);
/// Pregunta con varias opciones (botones); devuelve el índice elegido o -1 si
/// se cierra. En modo automático devuelve `autoAnswer`.
int choice(QWidget *parent, const QString &title, const QString &text, const QStringList &options, int autoAnswer = 0);
/// Advertencia crítica: «Continuar de todos modos» o «Cancelar» (por defecto).
/// En modo automático responde `autoAnswer` (-1 = cancelar).
bool critical(QWidget *parent, const QString &title, const QString &text, int autoAnswer = -1);
/// Respuesta automática de critical() cuando no se indica (pruebas).
void setCriticalAutoAnswer(bool proceed);
} // namespace popup

/// Muestra los avisos de calibración antes de exportar o enviar: cada aviso
/// crítico en su ventana (por defecto se cancela) y los demás juntos.
/// Devuelve true si el usuario decide continuar.
bool confirmCalibrationNotices(QWidget *parent, const std::vector<calib::Notice> &notices, const QString &action);

/// Comprobaciones de seguridad antes de ejecutar `file` (las usan la lista de
/// seguridad y el diálogo «Enviar a la CNC»).
QStringList safetyChecklistItems(const cam::GcodeFile &file, bool laser);

/// ¿El archivo usa el láser? (para los avisos de $32 y protección ocular)
bool fileUsesLaser(const cam::GcodeFile &f);

} // namespace adza::app
