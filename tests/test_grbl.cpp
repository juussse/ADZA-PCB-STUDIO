// SPDX-License-Identifier: MIT
// Etapa G: protocolo de GRBL 1.1, envío por conteo de caracteres y emulador.
#include <doctest.h>

#include "grbl/GrblEmulator.h"
#include "grbl/GrblProtocol.h"
#include "grbl/GrblStreamer.h"

#include <sstream>
#include <string>
#include <vector>

using namespace adza;
using namespace adza::grbl;

namespace {

std::vector<std::string> outLines(Emulator &e)
{
    std::vector<std::string> v;
    std::istringstream in(e.takeOutput());
    std::string l;
    while (std::getline(in, l)) {
        if (!l.empty() && l.back() == '\r')
            l.pop_back();
        if (!l.empty())
            v.push_back(l);
    }
    return v;
}

int count(const std::vector<std::string> &v, const std::string &s)
{
    int n = 0;
    for (const auto &l : v)
        n += l == s;
    return n;
}

bool contains(const std::vector<std::string> &v, const std::string &prefix)
{
    for (const auto &l : v)
        if (l.rfind(prefix, 0) == 0)
            return true;
    return false;
}

Status status(Emulator &e)
{
    e.receive("?");
    Status s;
    for (const auto &l : outLines(e))
        if (parseStatus(l, s))
            return s;
    FAIL("sin informe de estado");
    return s;
}

void runIdle(Emulator &e, double maxSeconds = 120)
{
    for (double t = 0; t < maxSeconds && e.state() != MachineState::Idle && e.state() != MachineState::Alarm; t += 0.05)
        e.advance(0.05);
}

} // namespace

TEST_CASE("GRBL: informes de estado, respuestas, errores y ajustes")
{
    Status s;
    REQUIRE(parseStatus("<Idle|MPos:1.000,2.500,-3.250|FS:0,0|WCO:0.500,0.500,-50.000>", s));
    CHECK(s.state == MachineState::Idle);
    CHECK(s.hasMPos);
    CHECK(s.hasWco);
    CHECK(s.hasWPos);   // deducida: MPos − WCO
    CHECK(s.wpos[0] == doctest::Approx(0.5));
    CHECK(s.wpos[2] == doctest::Approx(46.75));
    REQUIRE(parseStatus("<Hold:1|WPos:10.000,0.000,5.000|Bf:15,128|FS:350,10000|Ov:120,100,90|Pn:PZ|A:S>", s));
    CHECK(s.state == MachineState::Hold);
    CHECK(s.subState == 1);
    CHECK(s.hasWPos);
    CHECK_FALSE(s.hasMPos);
    CHECK(s.feed == doctest::Approx(350));
    CHECK(s.spindle == doctest::Approx(10000));
    CHECK(s.ovFeed == 120);
    CHECK(s.ovSpindle == 90);
    CHECK(s.plannerFree == 15);
    CHECK(s.pins == "PZ");
    CHECK_FALSE(parseStatus("<Bogus|MPos:0,0,0>", s));
    CHECK_FALSE(parseStatus("ok", s));
    CHECK(stateName(MachineState::Alarm) == "ALARMA");

    CHECK(classify("ok") == LineKind::Ok);
    CHECK(classify("error:22") == LineKind::Error);
    CHECK(classify("ALARM:5") == LineKind::Alarm);
    CHECK(classify("Grbl 1.1h ['$' for help]") == LineKind::Welcome);
    CHECK(classify("[PRB:1.000,2.000,-3.000:1]") == LineKind::Probe);
    CHECK(classify("[MSG:'$H'|'$X' to unlock]") == LineKind::Feedback);
    CHECK(classify("$110=1000.000") == LineKind::Setting);
    CHECK(welcomeVersion("Grbl 1.1h ['$' for help]") == "1.1h");
    CHECK(codeOf("error:9") == 9);
    CHECK(codeOf("ALARM:2") == 2);
    CHECK(codeOf("ok") == -1);
    CHECK(describe("error:9").find("desbloquee") != std::string::npos);
    CHECK(describe("ALARM:1").find("final de carrera") != std::string::npos);
    for (int c = 1; c <= 38; ++c)
        if (c < 18 || c > 19)
            CHECK(errorText(c) != "error desconocido");
    for (int c = 1; c <= 10; ++c)
        CHECK(alarmText(c) != "alarma desconocida");

    int id = 0;
    double v = 0;
    REQUIRE(parseSetting("$110=1500.000", id, v));
    CHECK(id == 110);
    CHECK(v == doctest::Approx(1500));
    REQUIRE(parseSetting("$0=10 (step pulse, usec)", id, v));
    CHECK(v == doctest::Approx(10));
    CHECK_FALSE(parseSetting("$N0=", id, v));
    CHECK(std::string(settingInfo(130).name).find("Recorrido") != std::string::npos);
    CHECK(knownSettings().size() >= 34);

    std::string name;
    double c3[3];
    int n = 0;
    REQUIRE(parseCoordinate("[G54:10.000,-5.000,-48.250]", name, c3, n));
    CHECK(name == "G54");
    CHECK(n == 3);
    CHECK(c3[2] == doctest::Approx(-48.25));
    REQUIRE(parseCoordinate("[TLO:0.000]", name, c3, n));
    CHECK(n == 1);
    REQUIRE(parseCoordinate("[PRB:1.000,2.000,3.000:1]", name, c3, n));
    CHECK(c3[1] == doctest::Approx(2));

    CHECK(cleanLine("  G1 X10 (corte) Y5 ; fin\r") == "G1 X10  Y5");
    CHECK(cleanLine("(solo comentario)").empty());
    CHECK(isMotion("G0 X10"));
    CHECK(isMotion("$J=G91 X1 F500"));
    CHECK(isMotion("G38.2 Z-5 F100"));
    CHECK(isMotion("X5 Y5"));
    CHECK_FALSE(isMotion("G10 L20 P1 X0"));
    CHECK_FALSE(isMotion("M3 S10000"));
    CHECK_FALSE(isMotion("$$"));
    CHECK_FALSE(isMotion("G4 P2"));
    CHECK(isRealtime('?'));
    CHECK(isRealtime(kJogCancel));
    CHECK_FALSE(isRealtime('G'));
}

TEST_CASE("GRBL: envío por conteo de caracteres")
{
    Streamer st(128);
    std::vector<std::string> prog;
    for (int i = 0; i < 40; ++i)
        prog.push_back("G1 X" + std::to_string(i) + ".123 Y" + std::to_string(i) + ".456 F300");
    for (const auto &l : prog)
        st.push(l);
    auto sent = st.take();
    REQUIRE_FALSE(sent.empty());
    CHECK(st.bytesInFlight() <= 128);
    CHECK(st.bytesInFlight() + static_cast<int>(prog[sent.size()].size()) + 1 > 128);   // la siguiente no cabe
    CHECK(st.take().empty());
    const size_t before = st.queued();
    auto ack = st.acknowledge();
    REQUIRE(ack);
    CHECK(ack->line == prog[0]);
    const auto more = st.take();
    CHECK(st.queued() < before);
    CHECK_FALSE(more.empty());
    CHECK(st.bytesInFlight() <= 128);
    // Una línea más larga que el búfer solo sale con el búfer vacío
    Streamer small(10);
    small.push("G1 X100.000 Y100.000");
    CHECK(small.take().size() == 1);
    small.push("G0 X1");
    CHECK(small.take().empty());
    small.acknowledge();
    CHECK(small.take().size() == 1);
    const auto left = small.clear();
    CHECK(left.size() == 1);
    CHECK(small.idle());
}

TEST_CASE("GRBL: emulador — saludo, movimiento, estado, pausa y reinicio")
{
    Emulator e;
    e.powerOn();
    auto out = outLines(e);
    CHECK(contains(out, "Grbl 1.1h"));
    CHECK(e.state() == MachineState::Idle);

    // «ok» al planificar; el movimiento lleva su tiempo
    e.receive("G21 G90\nG0 X10 Y5\n");
    out = outLines(e);
    CHECK(count(out, "ok") == 2);
    CHECK(e.state() == MachineState::Run);
    Status s = status(e);
    CHECK(s.state == MachineState::Run);
    runIdle(e);
    s = status(e);
    CHECK(s.state == MachineState::Idle);
    CHECK(s.mpos[0] == doctest::Approx(10.0));
    CHECK(s.mpos[1] == doctest::Approx(5.0));

    // Cero de trabajo y posición de trabajo
    e.receive("G10 L20 P1 X0 Y0\n");
    CHECK(count(outLines(e), "ok") == 1);
    e.receive("?");
    out = outLines(e);
    REQUIRE(out.size() == 1);
    REQUIRE(parseStatus(out[0], s));
    REQUIRE(s.hasWco);   // cambió: se informa
    CHECK(s.wco[0] == doctest::Approx(10.0));
    CHECK(s.wpos[0] == doctest::Approx(0.0));

    // Retención de avance: frena (Hold:1), se detiene (Hold:0) y sigue con «~»
    e.receive("G1 X50 F600\n");
    outLines(e);
    e.advance(0.5);
    e.receive("!");
    s = status(e);
    CHECK(s.state == MachineState::Hold);
    CHECK(s.subState == 1);
    e.advance(0.3);
    s = status(e);
    CHECK(s.subState == 0);
    const double held = s.mpos[0];
    e.advance(2.0);
    CHECK(status(e).mpos[0] == doctest::Approx(held));
    e.receive("~");
    runIdle(e);
    CHECK(status(e).mpos[0] == doctest::Approx(60.0));   // X50 de trabajo = 60 de máquina

    // Reinicio en reposo: sin alarma; reinicio en movimiento: ALARM:3
    e.receive(std::string(1, kSoftReset));
    out = outLines(e);
    CHECK(contains(out, "Grbl 1.1h"));
    CHECK_FALSE(contains(out, "ALARM"));
    e.receive("G1 X0 F300\n");
    outLines(e);
    e.advance(1.0);
    e.receive(std::string(1, kSoftReset));
    out = outLines(e);
    CHECK(contains(out, "ALARM:3"));
    CHECK(e.state() == MachineState::Alarm);
    // En alarma el G-code se rechaza hasta desbloquear
    e.receive("G0 X1\n");
    CHECK(count(outLines(e), "error:9") == 1);
    e.receive("$X\n");
    out = outLines(e);
    CHECK(contains(out, "[MSG:Caution: Unlocked]"));
    CHECK(e.state() == MachineState::Idle);
}

TEST_CASE("GRBL: emulador — sonda, órdenes $, movimiento manual, límites y ajustes en marcha")
{
    Emulator e;
    e.powerOn();
    outLines(e);
    // $$, $N=, $#, $G, $I
    e.receive("$$\n");
    auto out = outLines(e);
    CHECK(contains(out, "$110="));
    CHECK(contains(out, "$132="));
    CHECK(out.back() == "ok");
    e.receive("$110=1500\n$999=1\n$110=abc\n");
    out = outLines(e);
    CHECK(out == std::vector<std::string>({"ok", "error:3", "error:2"}));
    CHECK(e.settings()[110] == doctest::Approx(1500));
    e.receive("$#\n$G\n$I\n");
    out = outLines(e);
    CHECK(contains(out, "[G54:"));
    CHECK(contains(out, "[GC:"));
    CHECK(contains(out, "[VER:1.1h"));
    // $H sin búsqueda de origen
    e.receive("$H\n");
    CHECK(outLines(e) == std::vector<std::string>({"error:5"}));

    // Sonda: [PRB:…] y «ok» al terminar el recorrido
    e.receive("G0 X10 Y10\n");
    runIdle(e);
    outLines(e);
    e.receive("G91 G38.2 Z-20 F100\n");
    CHECK(outLines(e).empty());   // todavía bajando
    CHECK(e.state() == MachineState::Run);
    runIdle(e);
    out = outLines(e);
    REQUIRE(out.size() == 2);
    CHECK(out[0].rfind("[PRB:", 0) == 0);
    CHECK(out[0].find(":1]") != std::string::npos);
    CHECK(out[1] == "ok");
    e.receive("G90\n");
    outLines(e);

    // $ durante un movimiento: error:8
    e.receive("G0 Z-30\nG0 X30\n");
    outLines(e);
    e.receive("$$\n");
    CHECK(contains(outLines(e), "error:8"));
    runIdle(e);

    // Movimiento manual y cancelación
    e.receive("$J=G91 X20 F600\n");
    CHECK(count(outLines(e), "ok") == 1);
    CHECK(e.state() == MachineState::Jog);
    e.advance(0.5);
    e.receive(std::string(1, static_cast<char>(kJogCancel)));
    CHECK(e.state() == MachineState::Idle);
    double x, y, z;
    e.machinePosition(x, y, z);
    CHECK(x > 30.0);
    CHECK(x < 50.0);

    // Ajustes en marcha
    e.receive(std::string(1, static_cast<char>(kFeedOvPlus10)) + std::string(1, static_cast<char>(kSpindleOvMinus10)));
    CHECK(e.feedOverride() == 110);
    CHECK(e.spindleOverride() == 90);
    Status s;
    for (int i = 0; i < 3; ++i) {
        e.receive("?");
        for (const auto &l : outLines(e))
            if (parseStatus(l, s) && s.hasOverrides)
                i = 3;
    }
    CHECK(s.hasOverrides);
    CHECK(s.ovFeed == 110);
    e.receive(std::string(1, static_cast<char>(kFeedOv100)));
    CHECK(e.feedOverride() == 100);

    // Límites por software: jog fuera del recorrido → error:15
    e.settings()[20] = 1;
    e.receive("$J=G53 X10 F500\n");
    CHECK(contains(outLines(e), "error:15"));
    e.settings()[20] = 0;

    // Línea demasiado larga
    e.receive("G1 X1 (" + std::string(90, 'a') + ")\n");
    CHECK(contains(outLines(e), "ok"));   // el comentario no cuenta
    e.receive("G1 X1" + std::string(90, ' ') + "Y1\n");
    CHECK(contains(outLines(e), "error:11"));
}

TEST_CASE("GRBL: un programa completo por conteo de caracteres, sin desbordar el búfer")
{
    Emulator e;
    e.powerOn();
    outLines(e);
    Streamer st(128);
    std::vector<std::string> prog = {"G21 G90 G94", "G0 Z5", "M3 S10000", "G4 P1"};
    for (int i = 0; i < 60; ++i)
        prog.push_back("G1 X" + std::to_string(i % 20) + ".250 Y" + std::to_string(i / 3) + ".125 Z-0.080 F" +
                       std::to_string(200 + i));
    prog.push_back("G0 Z5");
    prog.push_back("M5");
    for (const auto &l : prog)
        st.push(l);
    int oks = 0, errors = 0;
    for (int step = 0; step < 200000 && (!st.idle()); ++step) {
        for (const auto &it : st.take())
            e.receive(it.line + "\n");
        for (const auto &l : outLines(e)) {
            const auto k = classify(l);
            if (k == LineKind::Ok || k == LineKind::Error) {
                REQUIRE(st.acknowledge());
                (k == LineKind::Ok ? oks : errors)++;
            }
        }
        e.advance(0.02);
    }
    CHECK(st.idle());
    CHECK_FALSE(e.rxOverflowed());
    CHECK(errors == 0);
    CHECK(oks == static_cast<int>(prog.size()));
    runIdle(e);
    CHECK(e.linesExecuted() == static_cast<int>(prog.size()));
    double x, y, z;
    e.machinePosition(x, y, z);
    CHECK(x == doctest::Approx(19.25));
    CHECK(e.spindleSpeed() == doctest::Approx(0));

    // Sin control de flujo (todo de golpe) el búfer se desborda: lo que el emisor debe evitar
    Emulator bad;
    bad.powerOn();
    std::string all;
    for (const auto &l : prog)
        all += l + "\n";
    bad.receive(all);
    CHECK(bad.rxOverflowed());
}
