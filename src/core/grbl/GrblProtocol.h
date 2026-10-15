// SPDX-License-Identifier: MIT
// Protocolo de GRBL 1.1 (Etapa G): lectura de las respuestas de la máquina,
// textos de errores y alarmas en español, ajustes $ y órdenes de tiempo real.
// Solo C++17: lo usan el enlace serie de la aplicación y el emulador de pruebas.
#pragma once

#include <map>
#include <optional>
#include <string>

namespace adza::grbl {

// --- Órdenes de tiempo real (un byte, se atienden al momento) ----------------
constexpr char kStatusQuery = '?';
constexpr char kFeedHold = '!';
constexpr char kCycleStart = '~';
constexpr char kSoftReset = 0x18;          // Ctrl-X
constexpr unsigned char kSafetyDoor = 0x84;
constexpr unsigned char kJogCancel = 0x85;
constexpr unsigned char kFeedOv100 = 0x90;
constexpr unsigned char kFeedOvPlus10 = 0x91;
constexpr unsigned char kFeedOvMinus10 = 0x92;
constexpr unsigned char kFeedOvPlus1 = 0x93;
constexpr unsigned char kFeedOvMinus1 = 0x94;
constexpr unsigned char kRapidOv100 = 0x95;
constexpr unsigned char kRapidOv50 = 0x96;
constexpr unsigned char kRapidOv25 = 0x97;
constexpr unsigned char kSpindleOv100 = 0x99;
constexpr unsigned char kSpindleOvPlus10 = 0x9A;
constexpr unsigned char kSpindleOvMinus10 = 0x9B;
constexpr unsigned char kSpindleOvPlus1 = 0x9C;
constexpr unsigned char kSpindleOvMinus1 = 0x9D;
constexpr unsigned char kSpindleStop = 0x9E;   // solo en retención de avance
constexpr unsigned char kFloodToggle = 0xA0;
constexpr unsigned char kMistToggle = 0xA1;

/// ¿Es una orden de tiempo real (no lleva salto de línea ni respuesta «ok»)?
bool isRealtime(unsigned char c);

/// Tamaño del búfer de recepción serie de GRBL (Arduino Uno / 328p).
constexpr int kRxBufferSize = 128;
/// Longitud máxima de una línea de G-code en GRBL (sin el salto de línea).
constexpr int kMaxLineLength = 80;

// --- Informe de estado <Idle|MPos:…|FS:…> ---------------------------------
enum class MachineState { Unknown, Idle, Run, Hold, Jog, Alarm, Door, Check, Home, Sleep };

struct Status {
    MachineState state = MachineState::Unknown;
    int subState = -1;                ///< Hold:0 (terminada) / Hold:1 (frenando), Door:n
    bool hasMPos = false, hasWPos = false, hasWco = false;
    double mpos[3] = {0, 0, 0};
    double wpos[3] = {0, 0, 0};
    double wco[3] = {0, 0, 0};
    bool hasFeed = false;
    double feed = 0, spindle = 0;     ///< avance real (mm/min) y velocidad programada del husillo
    bool hasOverrides = false;
    int ovFeed = 100, ovRapid = 100, ovSpindle = 100;
    bool hasBuffer = false;
    int plannerFree = 0, rxFree = 0;  ///< bloques libres del planificador y bytes libres del búfer serie
    std::string pins;                 ///< finales de carrera y entradas activas (p. ej. "XZP")
    int lineNumber = -1;
    std::string accessories;          ///< A:S (husillo horario), C (antihorario), F, M
};

/// Lee «<Idle|MPos:0.000,0.000,0.000|FS:0,0|WCO:…>». false si no es un informe.
bool parseStatus(const std::string &line, Status &out);

/// Nombre en español del estado (para la interfaz).
std::string stateName(MachineState s, int subState = -1);
/// El estado que GRBL escribe en el informe (Idle, Run, …).
std::string stateKeyword(MachineState s);

// --- Tipos de línea -------------------------------------------------------
enum class LineKind {
    Ok,          ///< «ok»
    Error,       ///< «error:N»
    Alarm,       ///< «ALARM:N»
    Status,      ///< «<…>»
    Welcome,     ///< «Grbl 1.1h ['$' for help]»
    Probe,       ///< «[PRB:x,y,z:1]»
    Feedback,    ///< otras «[…]»: [MSG:…], [GC:…], [G54:…], [VER:…], [OPT:…]
    Setting,     ///< «$N=valor» (respuesta a $$)
    Startup,     ///< «>G54G20:ok» (bloques de inicio)
    Other,
};
LineKind classify(const std::string &line);

/// Código de «error:N» o «ALARM:N» (−1 si no lo hay).
int codeOf(const std::string &line);
/// Texto en español de cada error de GRBL 1.1.
std::string errorText(int code);
/// Texto en español de cada alarma de GRBL 1.1 y lo que conviene hacer.
std::string alarmText(int code);
/// «error:9» → «error:9 (bloqueo por alarma: …)».
std::string describe(const std::string &line);

/// Versión del saludo («Grbl 1.1h ['$' for help]» → «1.1h»). Vacío si no es un saludo.
std::string welcomeVersion(const std::string &line);

// --- Ajustes $ -------------------------------------------------------------
struct SettingInfo {
    int id = -1;
    const char *name = "";     ///< descripción corta en español
    const char *unit = "";     ///< unidad o tipo («mm/min», «máscara», «booleano», …)
};
/// Descripción del ajuste $N (id −1 si GRBL 1.1 no lo define).
SettingInfo settingInfo(int id);
/// Todos los ajustes conocidos de GRBL 1.1, por número.
const std::map<int, SettingInfo> &knownSettings();
/// Lee «$110=1000.000». false si no es un ajuste.
bool parseSetting(const std::string &line, int &id, double &value);

/// Lee «[G54:1.000,2.000,3.000]» (también G55…G59, G28, G30, G92, TLO, PRB).
/// Devuelve el nombre y los valores (TLO solo trae uno).
bool parseCoordinate(const std::string &line, std::string &name, double v[3], int &count);

/// Línea de G-code lista para GRBL: sin comentarios (paréntesis y «;»), sin
/// espacios al principio y al final ni retornos de carro. Vacía si no queda nada.
std::string cleanLine(const std::string &line);

/// ¿La orden mueve la máquina (G0/G1/G2/G3/G38.x, $J=, $H)? Para esperar a que
/// termine antes de leer la posición.
bool isMotion(const std::string &line);

} // namespace adza::grbl
