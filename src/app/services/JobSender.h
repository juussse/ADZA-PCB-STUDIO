// SPDX-License-Identifier: MIT
// Envío del G-code a la máquina, línea a línea (como Candle).
//
// * Un trabajo son varios archivos (uno por herramienta o cara). Se envía uno
//   cada vez; al terminar, la pestaña CNC muestra la ventana de cambio de
//   herramienta antes del siguiente.
// * Cada línea (sin comentarios) tiene su estado: pendiente, enviada, hecha o
//   con error, y la respuesta de GRBL. Un error o una alarma detiene el envío.
// * Con la máquina SIMULADA las líneas salen al ritmo del planificador (con un
//   factor de velocidad) y la posición mostrada es la ordenada por el
//   programa en ese instante.
// * Con GRBL (Etapa G) las líneas salen por conteo de caracteres: tantas como
//   quepan en el búfer de 128 bytes; cada «ok» deja sitio para la siguiente.
//   La posición es la que informa la máquina y el archivo termina cuando todo
//   está confirmado y la máquina vuelve al reposo. La pausa es la retención
//   de avance de GRBL y «Detener» frena, espera y reinicia sin perder pasos.
#pragma once

#include "cam/GrblPost.h"
#include "gcode/GcodeProgram.h"

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <deque>
#include <memory>
#include <vector>

namespace adza::app {

class MachineLink;

struct SenderRow {
    enum State { Pending, Sent, Done, Error };
    int line = 0;           ///< línea del archivo (1 = primera)
    QString text;           ///< orden sin comentarios
    State state = Pending;
    QString reply;
};

class JobSender : public QObject {
    Q_OBJECT
public:
    enum class State { Idle, Running, Paused, FileDone, Finished, Stopped, Error };

    explicit JobSender(QObject *parent = nullptr);

    void setLink(MachineLink *link);
    void setLimits(const gcode::MotionLimits &l) { limits_ = l; }
    /// Carga un trabajo (archivos en orden). `source` describe su origen.
    void load(const std::vector<cam::GcodeFile> &files, const QString &source);
    void clear();

    int fileCount() const { return static_cast<int>(files_.size()); }
    int currentFile() const { return current_; }
    const cam::GcodeFile &file(int i) const { return files_[static_cast<size_t>(i)]; }
    const std::vector<cam::GcodeFile> &files() const { return files_; }
    std::shared_ptr<const gcode::Program> program(int i) const { return progs_[static_cast<size_t>(i)]; }
    QString source() const { return source_; }
    /// Filas del archivo mostrado.
    const std::vector<SenderRow> &rows() const { return rows_; }
    /// Muestra el archivo `i` sin enviarlo (las filas vuelven a «pendiente»).
    void showFile(int i);

    /// Empieza a enviar el archivo `i` (ya confirmado por el operador).
    bool startFile(int i);
    void pause();
    void resume();
    void stop();
    /// Velocidad del ensayo con la máquina simulada (1 = tiempo real).
    void setSpeed(double f) { speed_ = std::max(0.1, f); }
    State state() const { return state_; }
    bool busy() const { return state_ == State::Running || state_ == State::Paused; }

    /// Posición ordenada por el programa (trabajo) y movimientos completados.
    cam::Point3 position() const;
    size_t completedMoves() const;
    bool spindleOn() const;
    double elapsed() const { return clock_; }
    double total() const;
    int sentRows() const { return next_; }
    QString lastError() const { return error_; }

signals:
    void rowsReset();
    void rowChanged(int row);
    void progress();
    void fileFinished(int index);
    void stopped(const QString &why);
    void stateChanged();

private:
    void buildRows();
    void tick();
    void tickReal(double dt);
    void onResponse(const QString &line, const QString &reply, bool ok);
    void setState(State s);

    MachineLink *link_ = nullptr;
    gcode::MotionLimits limits_;
    std::vector<cam::GcodeFile> files_;
    std::vector<std::shared_ptr<const gcode::Program>> progs_;
    QString source_;
    int current_ = -1;
    std::vector<SenderRow> rows_;
    std::vector<double> rowStart_;     ///< instante del planificador en que empieza cada fila
    int next_ = 0;                     ///< siguiente fila por enviar
    std::deque<int> waiting_;          ///< filas enviadas esperando respuesta
    double clock_ = 0, speed_ = 1;
    quint64 doneSerial_ = 0;           ///< informe de estado a partir del cual vale «en reposo» (GRBL real)
    State state_ = State::Idle;
    QString error_;
    QTimer timer_;
    QElapsedTimer wall_;
};

} // namespace adza::app
