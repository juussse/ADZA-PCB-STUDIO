// SPDX-License-Identifier: MIT
// Pestaña Simulación: reproduce el G-code generado (o un archivo externo) con
// los tiempos del planificador, se detiene en cada pausa como lo haría la
// máquina y muestra la línea en ejecución.
//
// La simulación es geométrica: no demuestra que el material se haya retirado
// realmente (sujeción, desgaste o altura de la placa).
#pragma once

#include "cam/GrblPost.h"
#include "gcode/GcodeProgram.h"
#include "machine/MachineProfile.h"
#include "board/BoardSetup.h"

#include <QElapsedTimer>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <memory>
#include <vector>

class QComboBox;
class QLabel;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QSlider;
class QDoubleSpinBox;
class QCheckBox;

namespace adza::app {

class FloatingPanel;
class JobTimeline;
class SimulationView;
class SimulatedMachineLink;

class SimulationPage : public QWidget {
    Q_OBJECT
public:
    using MachineFn = std::function<machine::MachineProfile()>;
    struct Stock {
        double width = 100, height = 70, thickness = 1.6, copper = 0.035;
        bool doubleSided = false;
        bool copperOnTopSide = false;   ///< una cara: el cobre está en la cara superior
        board::FlipAxis flip = board::FlipAxis::AroundY;
        bool customMaterial = false;    ///< modo Sender estándar: colores del material
        QColor surface, deep;
    };
    using StockFn = std::function<Stock()>;

    SimulationPage(MachineFn machine, StockFn stock, QWidget *parent = nullptr);

    /// Carga los archivos generados por el postprocesador. `parsed` (opcional, uno por archivo):
    /// los programas ya interpretados con los límites de la máquina (no se vuelven a leer).
    void loadFiles(const std::vector<cam::GcodeFile> &files,
                   const std::vector<std::shared_ptr<const gcode::Program>> &parsed = {});
    /// Carga un G-code cualquiera (validación + simulación).
    void loadText(const QString &name, const std::string &text);

    void play();
    void pause();
    void seek(double seconds);
    bool isPlaying() const { return timer_.isActive(); }
    void togglePlay() { isPlaying() ? pause() : play(); }
    double time() const { return t_; }
    double totalTime() const;
    const gcode::Program *program() const { return prog_.get(); }
    int fileCount() const;
    /// Mensaje de la última parada (pausa del programa o fin).
    QString stopMessage() const { return stopMessage_; }
    int currentFile() const { return current_; }
    /// Muestra el archivo `index` del trabajo (los anteriores aparecen ya mecanizados).
    void showFile(int index) { selectFile(index); }

    /// Ensayo del trabajo completo: lista de seguridad y cada archivo en orden, sin
    /// ventanas entre archivos (igual que al reproducir: sigue hasta que se pulse Pausa).
    void startRehearsal();
    bool rehearsing() const { return rehearsal_; }
    SimulatedMachineLink *simulatedMachine() const { return simLink_; }

signals:
    /// Se pide volver a generar el programa desde la secuencia actual.
    void reloadRequested();

private:
    void selectFile(int index);
    void tick();
    void refreshTime();
    void openFile();
    void highlightLine(int line);
    void onFileFinished();
    bool confirmStart(int index);
    void refreshFileList();
    void refreshTimeline();

    MachineFn machine_;
    StockFn stock_;
    std::vector<cam::GcodeFile> files_;
    int current_ = -1;
    bool rehearsal_ = false;
    SimulatedMachineLink *simLink_;
    std::shared_ptr<const gcode::Program> prog_;
    std::vector<std::shared_ptr<const gcode::Program>> progs_;   ///< todos los archivos, ya interpretados
    void pushJobToView();
    double t_ = 0;
    size_t nextEvent_ = 0;     ///< primera pausa aún no alcanzada
    QString stopMessage_;
    int currentLine_ = -1;

    QTimer timer_;
    QElapsedTimer clock_;
    QElapsedTimer textClock_;   ///< último refresco de los textos durante la reproducción
    SimulationView *view_;
    QComboBox *fileCombo_, *speed_;
    QPushButton *btnPlay_, *btnRestart_, *btnNextPause_, *btnRehearse_;
    QSlider *slider_;
    JobTimeline *timeline_;
    QLabel *timeLabel_, *status_, *info_, *diag_;
    QListWidget *events_;
    QPlainTextEdit *code_;
    QDoubleSpinBox *zScale_;
    bool realProportions_ = false;   ///< material base: exageración ×1 en lugar de ×10
    QComboBox *camera_;
    QCheckBox *removal_, *paths_;
    FloatingPanel *codePanel_;
    std::vector<QLabel *> lineInfo_;
};

} // namespace adza::app
