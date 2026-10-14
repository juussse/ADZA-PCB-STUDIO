// SPDX-License-Identifier: MIT
// Diálogo «Enviar a la CNC» (al estilo del «Enviar impresión» de Bambu Studio):
// resumen del trabajo, correcciones que se aplicarán, avisos de calibración y
// comprobaciones de seguridad. El botón de envío solo se activa con todas las
// comprobaciones marcadas y, si hay un aviso crítico, aceptado expresamente.
//
// Sustituye, para el primer archivo, a la ventana de avisos de calibración y a
// la lista de seguridad; los archivos siguientes siguen pasando por la ventana
// de cambio de herramienta y su propia lista.
#pragma once

#include "cam/GrblPost.h"

#include <QDialog>

#include <functional>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QLabel;
class QPushButton;
class QVBoxLayout;

namespace adza::app {

class ProjectModel;

class SendJobDialog : public QDialog {
    Q_OBJECT
public:
    struct Job {
        QString source;                       ///< «Trabajo del proyecto…» o el nombre del archivo
        std::vector<cam::GcodeFile> files;
        bool project = false;                 ///< generado desde la secuencia (se le aplican correcciones)
        QString machine;                      ///< nombre de la máquina
        bool simulated = true;
    };
    /// Vuelve a generar el trabajo con las correcciones actuales (solo trabajos del proyecto).
    using ReloadFn = std::function<bool(Job &)>;

    SendJobDialog(ProjectModel *model, Job job, ReloadFn reload, QWidget *parent = nullptr);

    const Job &job() const { return job_; }
    /// Pruebas sin operador.
    void checkAll();
    void acceptRisk(bool on);
    bool canSend() const;
    bool hasCritical() const { return critical_ > 0; }
    QStringList noticeTexts() const { return noticeTexts_; }

private:
    void buildCorrections(QVBoxLayout *v);
    void storeCorrections();
    void refresh();
    void updateSend();

    ProjectModel *model_;
    Job job_;
    ReloadFn reload_;
    bool updating_ = false;
    int critical_ = 0;
    QStringList noticeTexts_;

    QLabel *summary_ = nullptr;
    QCheckBox *heightMap_ = nullptr, *share_ = nullptr, *risk_ = nullptr;
    QLabel *hmState_ = nullptr, *alignState_ = nullptr, *notices_ = nullptr;
    QButtonGroup *align_ = nullptr;
    QWidget *alignRow_ = nullptr;
    std::vector<QCheckBox *> checks_;
    QPushButton *send_ = nullptr;
};

} // namespace adza::app
