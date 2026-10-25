// SPDX-License-Identifier: MIT
// Etapa G: enlace con GRBL sobre el emulador por bytes y, en Linux, sobre un
// puerto serie de verdad (pseudoterminal) con Qt Serial Port.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include "calib/ProbeRoutines.h"
#include "machine/GrblCommands.h"
#include "services/GrblLink.h"
#include "services/JobSender.h"
#include "services/JogController.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>

#if defined(__linux__) && defined(ADZA_HAVE_SERIALPORT)
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <unistd.h>
#define ADZA_TEST_PTY 1
#endif

using namespace adza;
using namespace adza::app;

namespace {

bool waitFor(const std::function<bool()> &cond, int ms = 10000)
{
    QElapsedTimer t;
    t.start();
    while (!cond()) {
        if (t.elapsed() > ms)
            return false;
        QCoreApplication::processEvents(QEventLoop::AllEvents | QEventLoop::WaitForMoreEvents, 5);
    }
    return true;
}

struct Rig {
    EmulatorTransport *emu;
    GrblMachineLink link;
    /// Por defecto, a la velocidad máxima del emulador (las pruebas que miden tiempos o detienen un
    /// movimiento a medias indican la suya)
    explicit Rig(double scale = 1000.0)
        : emu(new EmulatorTransport(machine::genmitsu3020ProMaxV2())), link(emu)
    {
        emu->setTimeScale(scale);
    }
};

/// Transporte que no contesta nunca (un puerto que no es GRBL).
class MuteTransport : public GrblTransport {
public:
    QString description() const override { return QStringLiteral("puerto mudo"); }
    bool open(QString *) override { return open_ = true; }
    void close() override { open_ = false; }
    bool isOpen() const override { return open_; }
    void write(const QByteArray &) override {}
    bool open_ = false;
};

std::vector<cam::GcodeFile> program(int lines, double z = -0.08)
{
    cam::GcodeFile f;
    f.name = "prueba.nc";
    f.title = "Archivo 1 de 1";
    std::string t = "(Adza: prueba)\nG21 G90 G94\nG0 Z5\nM3 S10000\nG4 P0.5\n";
    for (int i = 0; i < lines; ++i)
        t += "G1 X" + std::to_string(5 + i % 25) + ".250 Y" + std::to_string(5 + i / 5) + ".125 Z" + gcode::formatNumber(z, 3)
             + " F" + std::to_string(400 + i) + "\n";
    t += "G0 Z5\nM5\nG0 X0 Y0\nM2\n";
    f.text = t;
    return {f};
}

} // namespace

TEST_CASE("Enlace GRBL: conexión, ajustes, estado y órdenes síncronas")
{
    Rig r;
    QStringList messages;
    QObject::connect(&r.link, &MachineLink::message, [&](const QString &m) { messages << m; });
    bool connectedSignal = false;
    QObject::connect(&r.link, &GrblMachineLink::connectionChanged, [&](bool on) { connectedSignal = on; });
    REQUIRE(r.link.connectMachine());
    CHECK(connectedSignal);
    CHECK(r.link.isConnected());
    CHECK_FALSE(r.link.isSimulated());
    CHECK(r.link.version() == "1.1h");
    CHECK(r.link.name().contains("Emulador"));
    CHECK(r.link.settings().count(110) == 1);
    CHECK(r.link.settings().at(110) == doctest::Approx(machine::genmitsu3020ProMaxV2().maxFeedXY));
    REQUIRE(waitFor([&] { return r.link.statusSerial() > 0; }));
    CHECK(r.link.status().state == grbl::MachineState::Idle);
    CHECK(r.link.stateText() == "En reposo");
    // Posición de trabajo con el origen G54 leído con $# (MPos 0,0,-40; WCO 0,0,-50)
    CHECK(r.link.workPosition().z() == doctest::Approx(10.0f));
    CHECK(r.link.workOffset().z() == doctest::Approx(-50.0f));

    // Movimiento síncrono: vuelve con la máquina ya en reposo y en el destino
    QString reply;
    REQUIRE(r.link.sendSync("G90 G0 X12 Y7", &reply));
    CHECK(reply.endsWith("ok"));
    CHECK(r.link.workPosition().x() == doctest::Approx(12.0f));
    CHECK(r.link.workPosition().y() == doctest::Approx(7.0f));
    // Cero de trabajo
    REQUIRE(r.link.sendSync(QString::fromStdString(machine::grbl::setAxesZero(true, true, false)), &reply));
    REQUIRE(waitFor([&] { return std::abs(r.link.workPosition().x()) < 1e-3; }, 3000));
    CHECK(r.link.workOffset().x() == doctest::Approx(12.0f));
    // Error de GRBL con su explicación
    CHECK_FALSE(r.link.sendSync("G1 X1", &reply));   // sin avance F
    CHECK(reply.contains("error:22"));
    CHECK(reply.contains("falta el avance"));
    // Línea demasiado larga: ni se envía
    CHECK_FALSE(r.link.sendSync("G1 X1" + QString(90, ' ') + "Y1", &reply));
    CHECK(reply.contains("error:11"));

    // Ajustes $$: escribir y releer
    QString err;
    REQUIRE(r.link.writeSetting(110, 1234.5, &err));
    CHECK(r.emu->emulator().settings()[110] == doctest::Approx(1234.5));
    REQUIRE(r.link.readSettings());
    CHECK(r.link.settings().at(110) == doctest::Approx(1234.5));

    // Sonda por la interfaz síncrona de la calibración: cero Z en la superficie
    REQUIRE(r.link.sendSync("G0 Z3", &reply));   // cerca de la superficie
    LinkGrblIO io(&r.link);
    for (const auto &l : machine::grbl::probeZ(machine::defaultContinuityProbe(), 2.0)) {
        const auto rep = io.send(l);
        INFO(l, " → ", rep.text);
        REQUIRE(rep.ok);
    }
    REQUIRE(waitFor([&] { return r.link.workPosition().z() > 1.9f; }, 3000));
    CHECK(r.link.workPosition().z() == doctest::Approx(2.0f).epsilon(0.01));
    CHECK(r.link.workOffset().z() == doctest::Approx(-50.0f).epsilon(0.001));   // la superficie está en Z máquina −50

    // Ajustes en marcha (tiempo real)
    r.link.realtime(grbl::kFeedOvPlus10);
    REQUIRE(waitFor([&] { return r.link.status().ovFeed == 110; }, 5000));
    r.link.realtime(grbl::kFeedOv100);
    REQUIRE(waitFor([&] { return r.link.status().ovFeed == 100; }, 5000));

    // Consola: «?» devuelve el informe de estado
    QString consoleReply;
    auto c = QObject::connect(&r.link, &MachineLink::response, [&](const QString &l, const QString &rep, bool) {
        if (l == "?")
            consoleReply = rep;
    });
    r.link.send("?");
    REQUIRE(waitFor([&] { return !consoleReply.isEmpty(); }, 3000));
    CHECK(consoleReply.startsWith("<Idle"));
    QObject::disconnect(c);

    r.link.disconnectMachine();
    CHECK_FALSE(r.link.isConnected());
    CHECK_FALSE(connectedSignal);
    CHECK_FALSE(r.link.sendSync("G0 X0", &reply));
    CHECK(reply.contains("sin conexión"));
}

TEST_CASE("Enlace GRBL: placa que no saluda, puerto que no es GRBL y cable desconectado")
{
    {
        Rig r;
        r.emu->setSilentOnOpen(true);   // solo contesta tras el reinicio por software
        REQUIRE(r.link.connectMachine(300));
        CHECK(r.link.version() == "1.1h");
    }
    {
        GrblMachineLink link(new MuteTransport);
        CHECK_FALSE(link.connectMachine(200));
        CHECK(link.lastError().contains("no contesta como GRBL"));
        CHECK_FALSE(link.isConnected());
    }
    {
        Rig r(1.0);
        REQUIRE(r.link.connectMachine());
        QString lost;
        QObject::connect(&r.link, &MachineLink::message, [&](const QString &m) {
            if (m.contains("Conexión perdida"))
                lost = m;
        });
        // Una orden pendiente cuando se desconecta el cable falla
        QString reply;
        QTimer::singleShot(200, r.emu, [&] { r.emu->simulateUnplug(); });
        CHECK_FALSE(r.link.sendSync("G0 X100 Y100", &reply, 10000));
        CHECK(reply.contains("conexión perdida"));
        CHECK_FALSE(r.link.isConnected());
        CHECK(lost.contains("cable"));
    }
}

TEST_CASE("Enlace GRBL: envío de un programa por conteo de caracteres, pausa y fin")
{
    Rig r(40.0);
    REQUIRE(r.link.connectMachine());
    JobSender sender;
    sender.setLink(&r.link);
    sender.load(program(120), "prueba");
    int maxInFlight = 0;
    QObject::connect(&sender, &JobSender::progress, [&] { maxInFlight = std::max(maxInFlight, r.link.pendingLines()); });
    REQUIRE(sender.startFile(0));
    CHECK(sender.state() == JobSender::State::Running);
    // Pausa: retención de avance de GRBL
    REQUIRE(waitFor([&] { return sender.sentRows() > 20; }));
    sender.pause();
    REQUIRE(waitFor([&] { return r.link.status().state == grbl::MachineState::Hold && r.link.status().subState == 0; }));
    const QVector3D held = r.link.workPosition();
    waitFor([] { return false; }, 300);
    CHECK((r.link.workPosition() - held).length() < 1e-3f);
    sender.resume();
    REQUIRE(waitFor([&] { return sender.state() == JobSender::State::Finished; }, 60000));
    for (const auto &row : sender.rows())
        CHECK(row.state == SenderRow::Done);
    CHECK_FALSE(r.emu->emulator().rxOverflowed());
    CHECK(maxInFlight > 1);                 // varias líneas en el búfer de GRBL a la vez
    CHECK(r.link.isIdle());
    CHECK(r.link.workPosition().x() == doctest::Approx(0.0f));   // G0 X0 Y0 final
    CHECK_FALSE(r.link.spindleRunning());
}

TEST_CASE("Enlace GRBL: detener sin perder la posición, alarma y error durante el envío")
{
    {
        Rig r(10.0);
        REQUIRE(r.link.connectMachine());
        JobSender sender;
        sender.setLink(&r.link);
        sender.load(program(200), "prueba");
        REQUIRE(sender.startFile(0));
        REQUIRE(waitFor([&] { return r.link.status().state == grbl::MachineState::Run && sender.sentRows() > 30; }));
        sender.stop();
        CHECK(sender.state() == JobSender::State::Stopped);
        REQUIRE(waitFor([&] { return r.link.status().state == grbl::MachineState::Idle; }, 5000));
        CHECK_FALSE(r.link.inAlarm());   // retención antes del reinicio: sin ALARM:3
        CHECK(r.emu->emulator().state() == grbl::MachineState::Idle);
        CHECK(r.link.pendingLines() == 0);
        CHECK_FALSE(r.link.spindleRunning());
    }
    {
        // Límites por software: el programa sale del recorrido → ALARM:2 detiene el envío
        Rig r(40.0);
        r.emu->emulator().settings()[20] = 1;
        REQUIRE(r.link.connectMachine());
        int alarm = 0;
        QObject::connect(&r.link, &GrblMachineLink::alarmRaised, [&](int c, const QString &) { alarm = c; });
        JobSender sender;
        sender.setLink(&r.link);
        QString why;
        QObject::connect(&sender, &JobSender::stopped, [&](const QString &w) { why = w; });
        sender.load(program(30), "prueba");   // X positivas en máquina: fuera del recorrido (0 … −300)
        REQUIRE(sender.startFile(0));
        const bool gotError = waitFor([&] { return sender.state() == JobSender::State::Error; }, 10000);
        INFO("estado ", static_cast<int>(sender.state()), " filas ", sender.sentRows(), " alarma ", alarm, " máquina ",
             r.link.stateText().toStdString(), " pendientes ", r.link.pendingLines());
        REQUIRE(gotError);
        CHECK(alarm == 2);
        CHECK(r.link.inAlarm());
        CHECK(why.contains("ALARM:2"));
        // En alarma no se puede empezar otro archivo
        CHECK_FALSE(sender.startFile(0));
        QString reply;
        REQUIRE(r.link.sendSync("$X", &reply));
        REQUIRE(waitFor([&] { return !r.link.inAlarm(); }, 3000));
    }
    {
        // Un error de GRBL en una línea detiene el envío con su explicación
        Rig r(40.0);
        REQUIRE(r.link.connectMachine());
        JobSender sender;
        sender.setLink(&r.link);
        auto files = program(10);
        files[0].text = "G21 G90\nG0 Z5\nG1 X3\n";   // G1 sin avance → error:22
        sender.load(files, "prueba");
        QString why;
        QObject::connect(&sender, &JobSender::stopped, [&](const QString &w) { why = w; });
        REQUIRE(sender.startFile(0));
        REQUIRE(waitFor([&] { return sender.state() == JobSender::State::Error; }, 10000));
        CHECK(why.contains("error:22"));
        CHECK(why.contains("Línea 3"));
        // Tras un error se frena y se vacía el búfer de GRBL: nada más se ejecuta
        REQUIRE(waitFor([&] { return r.link.isIdle(); }, 5000));
        CHECK_FALSE(r.link.inAlarm());
        CHECK(r.link.pendingLines() == 0);
    }
}


TEST_CASE("Movimiento continuo: se mueve mientras se mantiene y para al soltar")
{
    Rig r(1.0);   // tiempo real: se mide cuánto se mueve
    REQUIRE(r.link.connectMachine());
    JogController jog;
    jog.setLink(&r.link);
    const float x0 = r.link.workPosition().x();
    jog.move({1, 0, 0}, 600, 300);   // 10 mm/s
    CHECK(jog.active());
    int maxBlocks = 0;
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 1000) {
        maxBlocks = std::max(maxBlocks, static_cast<int>(r.emu->emulator().plannerBlocks()));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
    }
    REQUIRE(waitFor([&] { return r.link.workPosition().x() > x0 + 5.0f; }, 2000));
    CHECK(maxBlocks <= 5);   // nunca más de ~0,3 s de movimiento por delante
    CHECK(r.link.status().state == grbl::MachineState::Jog);
    jog.stop();
    CHECK_FALSE(jog.active());
    REQUIRE(waitFor([&] { return r.link.status().state == grbl::MachineState::Idle; }, 2000));
    double mx, my, mz;
    r.emu->emulator().machinePosition(mx, my, mz);
    const double stopped = mx;
    waitFor([] { return false; }, 400);
    r.emu->emulator().machinePosition(mx, my, mz);
    CHECK(mx == doctest::Approx(stopped));      // soltar = parar: no sigue
    CHECK(stopped - x0 < 16.0);                  // ~1 s a 10 mm/s, sin pasos de más
    CHECK(r.emu->emulator().plannerBlocks() == 0);

    // Diagonal y Z
    jog.move({0, 1, 1}, 600, 300);
    waitFor([] { return false; }, 300);
    jog.stop();
    REQUIRE(waitFor([&] { return r.link.isIdle(); }, 2000));
    CHECK(r.link.workPosition().y() > 0.5f);
    CHECK(r.link.workPosition().z() > 10.2f);

    // Fuera del recorrido (límites por software): GRBL rechaza el paso y se detiene con aviso
    r.emu->emulator().settings()[20] = 1;
    QString why;
    QObject::connect(&jog, &JogController::interrupted, [&](const QString &w) { why = w; });
    jog.move({1, 0, 0}, 600, 300);   // X de máquina ya positiva → error:15
    REQUIRE(waitFor([&] { return !jog.active(); }, 3000));
    CHECK(why.contains("error:15"));
}

#ifdef ADZA_TEST_PTY
TEST_CASE("Enlace GRBL: puerto serie real (pseudoterminal) con Qt Serial Port")
{
    int master = -1, slave = -1;
    char name[128] = {0};
    REQUIRE(openpty(&master, &slave, name, nullptr, nullptr) == 0);
    termios t;
    tcgetattr(slave, &t);
    cfmakeraw(&t);
    tcsetattr(slave, TCSANOW, &t);
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    // El emulador al otro lado del cable
    grbl::Emulator emu;
    emu.setTimeScale(25);
    auto pushOut = [&] {
        const std::string o = emu.takeOutput();
        if (!o.empty())
            REQUIRE(::write(master, o.data(), o.size()) == static_cast<ssize_t>(o.size()));
    };
    QSocketNotifier notifier(master, QSocketNotifier::Read);
    QObject::connect(&notifier, &QSocketNotifier::activated, [&] {
        char buf[512];
        ssize_t n;
        while ((n = ::read(master, buf, sizeof buf)) > 0)
            emu.receive(std::string(buf, static_cast<size_t>(n)));
        pushOut();
    });
    QElapsedTimer clock;
    clock.start();
    QTimer tick;
    QObject::connect(&tick, &QTimer::timeout, [&] {
        emu.advance(clock.restart() / 1000.0);
        pushOut();
    });
    tick.start(10);
    GrblMachineLink link(new SerialTransport(QString::fromLatin1(name), 115200));
    // La placa no saluda al abrir: el enlace envía Ctrl-X y GRBL contesta
    INFO(link.lastError().toStdString());
    REQUIRE(link.connectMachine(500));
    CHECK(link.version() == "1.1h");
    QString reply;
    REQUIRE(link.sendSync("G90 G0 X3 Y4", &reply));
    double x, y, z;
    emu.machinePosition(x, y, z);
    CHECK(x == doctest::Approx(3.0));
    CHECK(link.workPosition().y() == doctest::Approx(4.0f));
    link.disconnectMachine();
    ::close(slave);
    ::close(master);
}
#endif

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    doctest::Context ctx(argc, argv);
    return ctx.run();
}
