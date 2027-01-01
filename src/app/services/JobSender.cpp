// SPDX-License-Identifier: MIT
#include "JobSender.h"

#include "MachineLink.h"

#include <QPointer>
#include <QVector3D>

#include <algorithm>
#include <sstream>

namespace adza::app {

JobSender::JobSender(QObject *parent) : QObject(parent)
{
    timer_.setInterval(30);
    connect(&timer_, &QTimer::timeout, this, &JobSender::tick);
}

void JobSender::setLink(MachineLink *link)
{
    if (link_)
        disconnect(link_, nullptr, this, nullptr);
    link_ = link;
    if (link_)
        connect(link_, &MachineLink::response, this, &JobSender::onResponse);
}

void JobSender::clear()
{
    stop();
    files_.clear();
    progs_.clear();
    rows_.clear();
    rowStart_.clear();
    current_ = -1;
    source_.clear();
    setState(State::Idle);
    emit rowsReset();
}

void JobSender::load(const std::vector<cam::GcodeFile> &files, const QString &source)
{
    if (busy())
        stop();
    files_ = files;
    source_ = source;
    progs_.clear();
    for (const auto &f : files_)
        progs_.push_back(std::make_shared<gcode::Program>(gcode::parseProgram(f.text, limits_)));
    current_ = files_.empty() ? -1 : 0;
    error_.clear();
    setState(State::Idle);
    buildRows();
}

void JobSender::showFile(int i)
{
    if (busy() || i < 0 || i >= fileCount())
        return;
    current_ = i;
    buildRows();
}

void JobSender::buildRows()
{
    rows_.clear();
    rowStart_.clear();
    next_ = 0;
    waiting_.clear();
    clock_ = 0;
    if (current_ >= 0) {
        std::istringstream in(files_[static_cast<size_t>(current_)].text);
        std::string l;
        int n = 0;
        while (std::getline(in, l)) {
            ++n;
            // Sin comentarios ni espacios sobrantes (GRBL tiene un búfer de 128 caracteres)
            std::string code;
            int paren = 0;
            for (char c : l) {
                if (c == '(')
                    ++paren;
                else if (c == ')')
                    paren = std::max(0, paren - 1);
                else if (c == ';')
                    break;
                else if (!paren && c != '\r')
                    code.push_back(c);
            }
            const auto a = code.find_first_not_of(" \t"), b = code.find_last_not_of(" \t");
            if (a == std::string::npos)
                continue;
            SenderRow r;
            r.line = n;
            r.text = QString::fromStdString(code.substr(a, b - a + 1));
            rows_.push_back(r);
        }
        // Instante en que empieza cada fila según el planificador
        const auto &mv = progs_[static_cast<size_t>(current_)]->moves;
        size_t k = 0;
        for (const auto &r : rows_) {
            while (k < mv.size() && mv[k].line < r.line)
                ++k;
            if (k < mv.size() && mv[k].line == r.line)
                rowStart_.push_back(mv[k].t0);
            else
                rowStart_.push_back(k > 0 ? mv[k - 1].t1 : 0.0);
        }
    }
    emit rowsReset();
    emit progress();
}

bool JobSender::startFile(int i)
{
    if (!link_ || i < 0 || i >= fileCount() || busy())
        return false;
    current_ = i;
    buildRows();
    error_.clear();
    doneSerial_ = 0;
    if (!link_->isSimulated() && !link_->isIdle()) {
        error_ = QStringLiteral("La máquina no está en reposo (%1): no se empieza el archivo.").arg(link_->stateText());
        setState(State::Error);
        emit stopped(error_);
        return false;
    }
    setState(State::Running);
    wall_.start();
    timer_.start();
    tick();
    return true;
}

void JobSender::pause()
{
    if (state_ != State::Running)
        return;
    if (link_ && !link_->isSimulated()) {
        // GRBL real: retención de avance; el envío sigue llenando el búfer (no se mueve)
        link_->realtime('!');
    } else {
        timer_.stop();
    }
    setState(State::Paused);
}

void JobSender::resume()
{
    if (state_ != State::Paused)
        return;
    if (link_ && !link_->isSimulated())
        link_->realtime('~');
    setState(State::Running);
    wall_.start();
    timer_.start();
}

void JobSender::stop()
{
    if (!busy())
        return;
    timer_.stop();
    const int line = next_ > 0 ? rows_[static_cast<size_t>(next_ - 1)].line : 0;
    setState(State::Stopped);
    // Simulada: parar el husillo. GRBL: retención, esperar a que pare y reiniciar (sin perder la posición)
    if (link_)
        link_->stopMotion();
    emit stopped(QStringLiteral("Envío detenido por el usuario en la línea %1.").arg(line));
}

double JobSender::total() const
{
    return current_ >= 0 ? progs_[static_cast<size_t>(current_)]->totalSeconds : 0;
}

cam::Point3 JobSender::position() const
{
    if (link_ && !link_->isSimulated()) {
        const QVector3D p = link_->workPosition();   // la posición real que informa GRBL
        return {p.x(), p.y(), p.z()};
    }
    if (current_ < 0 || progs_[static_cast<size_t>(current_)]->moves.empty())
        return {};
    return progs_[static_cast<size_t>(current_)]->positionAt(std::min(clock_, total()));
}

size_t JobSender::completedMoves() const
{
    if (current_ < 0)
        return 0;
    const auto &p = *progs_[static_cast<size_t>(current_)];
    if (p.moves.empty())
        return 0;
    size_t cur = 0;
    p.positionAt(std::min(clock_, total()), &cur);
    if (cur < p.moves.size() && clock_ >= p.moves[cur].t1)
        ++cur;
    return cur;
}

bool JobSender::spindleOn() const
{
    if (link_ && !link_->isSimulated())
        return link_->spindleRunning();
    if (current_ < 0 || !busy())
        return false;
    const auto &p = *progs_[static_cast<size_t>(current_)];
    if (p.moves.empty())
        return false;
    size_t cur = 0;
    p.positionAt(std::min(clock_, total()), &cur);
    const auto &m = p.moves[std::min(cur, p.moves.size() - 1)];
    if (m.spindleDir == 0 || m.spindle <= 0)
        return false;
    // Láser (modo láser de GRBL, $32=1): solo emite en los movimientos de corte; en los
    // rápidos (G0) se apaga aunque M3/M4 siga activo.
    if (m.kind == gcode::MoveKind::Rapid) {
        const auto &f = files_[static_cast<size_t>(current_)];
        bool laser = f.hasTool && f.tool.type == tools::ToolType::Laser;
        for (const auto &[line, tool] : f.toolsByLine) {
            if (line > m.line)
                break;
            laser = tool.type == tools::ToolType::Laser;
        }
        if (laser)
            return false;
    }
    return true;
}

void JobSender::tick()
{
    if (state_ != State::Running && !(state_ == State::Paused && link_ && !link_->isSimulated()))
        return;
    const double dt = wall_.restart() / 1000.0;
    if (link_ && !link_->isSimulated()) {
        tickReal(dt);
        return;
    }
    clock_ += dt * speed_;
    // Envía todo lo que ya debería haber empezado
    while (state_ == State::Running && next_ < static_cast<int>(rows_.size()) && rowStart_[static_cast<size_t>(next_)] <= clock_) {
        const int r = next_++;
        rows_[static_cast<size_t>(r)].state = SenderRow::Sent;
        waiting_.push_back(r);
        emit rowChanged(r);
        link_->send(rows_[static_cast<size_t>(r)].text);   // la máquina simulada responde aquí mismo
    }
    emit progress();
    if (state_ == State::Running && next_ >= static_cast<int>(rows_.size()) && waiting_.empty() && clock_ >= total()) {
        timer_.stop();
        clock_ = total();
        setState(current_ + 1 < fileCount() ? State::FileDone : State::Finished);
        emit progress();
        emit fileFinished(current_);
    }
}

void JobSender::tickReal(double dt)
{
    // El reloj solo avanza mientras la máquina trabaja (no en pausa)
    if (state_ == State::Running)
        clock_ = std::min(clock_ + dt, std::max(total(), clock_));
    // Conteo de caracteres: tantas líneas como quepan en el búfer de GRBL
    while (busy() && next_ < static_cast<int>(rows_.size())
           && link_->canAccept(static_cast<int>(rows_[static_cast<size_t>(next_)].text.size()))) {
        const int r = next_++;
        rows_[static_cast<size_t>(r)].state = SenderRow::Sent;
        waiting_.push_back(r);
        emit rowChanged(r);
        link_->send(rows_[static_cast<size_t>(r)].text);
        if (!busy())
            return;   // un error o una alarma detuvo el envío
    }
    emit progress();
    if (state_ != State::Running || next_ < static_cast<int>(rows_.size()) || !waiting_.empty())
        return;
    // Todo confirmado: falta que la máquina termine los movimientos planificados
    if (doneSerial_ == 0)
        doneSerial_ = link_->statusSerial() + 1;
    if (link_->statusSerial() > doneSerial_ && link_->isIdle()) {
        timer_.stop();
        clock_ = std::max(clock_, total());
        doneSerial_ = 0;
        setState(current_ + 1 < fileCount() ? State::FileDone : State::Finished);
        emit progress();
        emit fileFinished(current_);
    }
}

void JobSender::onResponse(const QString &line, const QString &reply, bool ok)
{
    if (waiting_.empty())
        return;   // orden manual (consola, calibración)
    const int r = waiting_.front();
    if (rows_[static_cast<size_t>(r)].text != line)
        return;
    waiting_.pop_front();
    auto &row = rows_[static_cast<size_t>(r)];
    row.state = ok ? SenderRow::Done : SenderRow::Error;
    row.reply = reply;
    emit rowChanged(r);
    if (!ok && busy()) {
        timer_.stop();
        error_ = QStringLiteral("Línea %1 «%2»: %3").arg(row.line).arg(row.text, reply);
        setState(State::Error);
        // GRBL real: las líneas que ya estaban en su búfer se ejecutarían igual. Se frena
        // y se vacía (retención + reinicio) en cuanto termine este aviso.
        if (link_ && !link_->isSimulated() && !link_->inAlarm() && link_->isConnected()) {
            QPointer<MachineLink> l(link_);
            QTimer::singleShot(0, this, [l] {
                if (l)
                    l->stopMotion();
            });
        }
        emit stopped(error_);
    }
}

void JobSender::setState(State s)
{
    if (state_ == s)
        return;
    state_ = s;
    emit stateChanged();
}

} // namespace adza::app
