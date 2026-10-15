// SPDX-License-Identifier: MIT
#include "GrblProtocol.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <sstream>
#include <vector>

namespace adza::grbl {

namespace {

std::vector<std::string> split(const std::string &s, char sep)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == sep) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(c);
        }
    }
    out.push_back(cur);
    return out;
}

bool toDouble(const std::string &s, double &v)
{
    if (s.empty())
        return false;
    char *end = nullptr;
    v = std::strtod(s.c_str(), &end);
    return end && *end == '\0';
}

bool readTriple(const std::string &s, double v[3], int &count)
{
    const auto parts = split(s, ',');
    count = 0;
    for (size_t i = 0; i < parts.size() && i < 3; ++i) {
        if (!toDouble(parts[i], v[i]))
            return false;
        ++count;
    }
    return count > 0;
}

std::string trim(const std::string &s)
{
    const auto a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return {};
    const auto b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

} // namespace

bool isRealtime(unsigned char c)
{
    return c == '?' || c == '!' || c == '~' || c == 0x18 || c >= 0x80;
}

bool parseStatus(const std::string &raw, Status &out)
{
    const std::string line = trim(raw);
    if (line.size() < 3 || line.front() != '<' || line.back() != '>')
        return false;
    const auto fields = split(line.substr(1, line.size() - 2), '|');
    if (fields.empty())
        return false;
    Status s;
    // Estado (con subestado opcional: Hold:0, Door:1)
    {
        const auto st = split(fields[0], ':');
        static const std::map<std::string, MachineState> names = {
            {"Idle", MachineState::Idle}, {"Run", MachineState::Run},     {"Hold", MachineState::Hold},
            {"Jog", MachineState::Jog},   {"Alarm", MachineState::Alarm}, {"Door", MachineState::Door},
            {"Check", MachineState::Check}, {"Home", MachineState::Home}, {"Sleep", MachineState::Sleep}};
        const auto it = names.find(st[0]);
        if (it == names.end())
            return false;
        s.state = it->second;
        if (st.size() > 1)
            s.subState = std::atoi(st[1].c_str());
    }
    for (size_t i = 1; i < fields.size(); ++i) {
        const auto &f = fields[i];
        const auto colon = f.find(':');
        if (colon == std::string::npos)
            continue;
        const std::string key = f.substr(0, colon), val = f.substr(colon + 1);
        int n = 0;
        double v[3] = {0, 0, 0};
        if (key == "MPos" && readTriple(val, v, n) && n == 3) {
            std::copy(v, v + 3, s.mpos);
            s.hasMPos = true;
        } else if (key == "WPos" && readTriple(val, v, n) && n == 3) {
            std::copy(v, v + 3, s.wpos);
            s.hasWPos = true;
        } else if (key == "WCO" && readTriple(val, v, n) && n == 3) {
            std::copy(v, v + 3, s.wco);
            s.hasWco = true;
        } else if ((key == "FS" || key == "F") && readTriple(val, v, n)) {
            s.hasFeed = true;
            s.feed = v[0];
            s.spindle = n > 1 ? v[1] : 0;
        } else if (key == "Ov" && readTriple(val, v, n) && n == 3) {
            s.hasOverrides = true;
            s.ovFeed = static_cast<int>(v[0]);
            s.ovRapid = static_cast<int>(v[1]);
            s.ovSpindle = static_cast<int>(v[2]);
        } else if (key == "Bf" && readTriple(val, v, n) && n == 2) {
            s.hasBuffer = true;
            s.plannerFree = static_cast<int>(v[0]);
            s.rxFree = static_cast<int>(v[1]);
        } else if (key == "Pn") {
            s.pins = val;
        } else if (key == "Ln") {
            s.lineNumber = std::atoi(val.c_str());
        } else if (key == "A") {
            s.accessories = val;
        }
    }
    // Si solo llega una de las dos posiciones y se conoce WCO, se deduce la otra
    if (s.hasMPos && s.hasWco && !s.hasWPos) {
        for (int k = 0; k < 3; ++k)
            s.wpos[k] = s.mpos[k] - s.wco[k];
        s.hasWPos = true;
    } else if (s.hasWPos && s.hasWco && !s.hasMPos) {
        for (int k = 0; k < 3; ++k)
            s.mpos[k] = s.wpos[k] + s.wco[k];
        s.hasMPos = true;
    }
    out = s;
    return true;
}

std::string stateKeyword(MachineState s)
{
    switch (s) {
    case MachineState::Idle: return "Idle";
    case MachineState::Run: return "Run";
    case MachineState::Hold: return "Hold";
    case MachineState::Jog: return "Jog";
    case MachineState::Alarm: return "Alarm";
    case MachineState::Door: return "Door";
    case MachineState::Check: return "Check";
    case MachineState::Home: return "Home";
    case MachineState::Sleep: return "Sleep";
    case MachineState::Unknown: break;
    }
    return "?";
}

std::string stateName(MachineState s, int sub)
{
    switch (s) {
    case MachineState::Idle: return "En reposo";
    case MachineState::Run: return "Trabajando";
    case MachineState::Hold: return sub == 1 ? "Pausa (frenando)" : "En pausa";
    case MachineState::Jog: return "Moviendo a mano";
    case MachineState::Alarm: return "ALARMA";
    case MachineState::Door: return "Puerta abierta";
    case MachineState::Check: return "Modo comprobación";
    case MachineState::Home: return "Buscando el origen";
    case MachineState::Sleep: return "En reposo profundo";
    case MachineState::Unknown: break;
    }
    return "Desconocido";
}

LineKind classify(const std::string &raw)
{
    const std::string l = trim(raw);
    if (l == "ok")
        return LineKind::Ok;
    if (l.rfind("error:", 0) == 0)
        return LineKind::Error;
    if (l.rfind("ALARM:", 0) == 0)
        return LineKind::Alarm;
    if (l.size() >= 2 && l.front() == '<' && l.back() == '>')
        return LineKind::Status;
    if (l.rfind("Grbl ", 0) == 0 || l.rfind("GrblHAL ", 0) == 0)
        return LineKind::Welcome;
    if (l.rfind("[PRB:", 0) == 0)
        return LineKind::Probe;
    if (!l.empty() && l.front() == '[')
        return LineKind::Feedback;
    if (l.size() > 2 && l[0] == '$' && std::isdigit(static_cast<unsigned char>(l[1])) && l.find('=') != std::string::npos)
        return LineKind::Setting;
    if (!l.empty() && l.front() == '>')
        return LineKind::Startup;
    return LineKind::Other;
}

int codeOf(const std::string &raw)
{
    const std::string l = trim(raw);
    const auto colon = l.find(':');
    if (colon == std::string::npos)
        return -1;
    const std::string head = l.substr(0, colon);
    if (head != "error" && head != "ALARM")
        return -1;
    size_t i = colon + 1, j = i;
    while (j < l.size() && std::isdigit(static_cast<unsigned char>(l[j])))
        ++j;
    if (j == i)
        return -1;
    return std::atoi(l.substr(i, j - i).c_str());
}

std::string errorText(int c)
{
    switch (c) {
    case 1: return "falta la letra de la orden (G, M, X…)";
    case 2: return "número incorrecto o ausente";
    case 3: return "orden $ no reconocida";
    case 4: return "valor negativo donde se espera uno positivo";
    case 5: return "búsqueda de origen desactivada ($22=0)";
    case 6: return "pulso de paso demasiado corto (mínimo 3 µs)";
    case 7: return "error al leer la EEPROM: se restauraron los valores por defecto";
    case 8: return "la orden $ solo se acepta con la máquina en reposo";
    case 9: return "G-code bloqueado por alarma o movimiento manual: desbloquee con $X o busque el origen con $H";
    case 10: return "los límites por software necesitan la búsqueda de origen activada";
    case 11: return "línea demasiado larga (máximo 80 caracteres)";
    case 12: return "la velocidad pedida supera la frecuencia máxima de pasos";
    case 13: return "puerta de seguridad abierta";
    case 14: return "texto de compilación o de inicio demasiado largo";
    case 15: return "el movimiento manual saldría del recorrido de la máquina";
    case 16: return "orden de movimiento manual ($J=) incorrecta";
    case 17: return "el modo láser necesita la salida PWM";
    case 20: return "orden de G-code no admitida";
    case 21: return "dos órdenes del mismo grupo modal en una línea";
    case 22: return "falta el avance (F)";
    case 23: return "la orden necesita un valor entero";
    case 24: return "dos órdenes que usan los ejes en la misma línea";
    case 25: return "palabra repetida en la línea";
    case 26: return "faltan los ejes en una orden que los necesita";
    case 27: return "número de línea (N) no válido";
    case 28: return "falta un valor obligatorio";
    case 29: return "sistema de coordenadas G59.x no admitido";
    case 30: return "G53 solo con G0 o G1";
    case 31: return "ejes en una línea que no los usa";
    case 32: return "arco G2/G3 sin ejes en el plano activo";
    case 33: return "destino del movimiento no válido";
    case 34: return "radio del arco incorrecto";
    case 35: return "arco G2/G3 sin desplazamiento en el plano";
    case 36: return "palabras sobrantes en la línea";
    case 37: return "G43.1 solo en el eje de la herramienta";
    case 38: return "número de herramienta demasiado grande";
    default: break;
    }
    return "error desconocido";
}

std::string alarmText(int c)
{
    switch (c) {
    case 1: return "final de carrera activado (límite físico): la posición se perdió; busque el origen ($H) antes de seguir";
    case 2: return "el movimiento saldría del recorrido de la máquina (límite por software); la posición se conserva";
    case 3: return "reinicio durante un movimiento: la posición puede haberse perdido; busque el origen o vuelva a fijar el cero";
    case 4: return "la sonda ya estaba activada antes de empezar: revise la pinza y el cable";
    case 5: return "la sonda no tocó nada en todo el recorrido: compruebe la conexión de la sonda";
    case 6: return "búsqueda de origen interrumpida (reinicio)";
    case 7: return "búsqueda de origen interrumpida (puerta de seguridad)";
    case 8: return "búsqueda de origen: no se liberó el final de carrera (aumente $27)";
    case 9: return "búsqueda de origen: no se encontró el final de carrera";
    case 10: return "búsqueda de origen: final de carrera activado en los dos sentidos";
    default: break;
    }
    return "alarma desconocida";
}

std::string describe(const std::string &raw)
{
    const std::string l = trim(raw);
    const int c = codeOf(l);
    if (c < 0)
        return l;
    const std::string head = l.substr(0, l.find(':'));
    return head + ":" + std::to_string(c) + " (" + (head == "error" ? errorText(c) : alarmText(c)) + ")";
}

std::string welcomeVersion(const std::string &raw)
{
    const std::string l = trim(raw);
    if (classify(l) != LineKind::Welcome)
        return {};
    const auto sp = l.find(' ');
    std::string rest = l.substr(sp + 1);
    const auto end = rest.find(' ');
    return end == std::string::npos ? rest : rest.substr(0, end);
}

const std::map<int, SettingInfo> &knownSettings()
{
    static const std::map<int, SettingInfo> s = {
        {0, {0, "Duración del pulso de paso", "µs"}},
        {1, {1, "Espera antes de desactivar los motores", "ms"}},
        {2, {2, "Invertir el pulso de paso", "máscara"}},
        {3, {3, "Invertir la dirección de los ejes", "máscara"}},
        {4, {4, "Invertir la habilitación de los motores", "sí/no"}},
        {5, {5, "Invertir los finales de carrera", "sí/no"}},
        {6, {6, "Invertir la entrada de la sonda", "sí/no"}},
        {10, {10, "Contenido del informe de estado", "máscara"}},
        {11, {11, "Desviación en las esquinas", "mm"}},
        {12, {12, "Tolerancia de los arcos", "mm"}},
        {13, {13, "Informar en pulgadas", "sí/no"}},
        {20, {20, "Límites por software", "sí/no"}},
        {21, {21, "Límites físicos (finales de carrera)", "sí/no"}},
        {22, {22, "Búsqueda de origen", "sí/no"}},
        {23, {23, "Sentido de la búsqueda de origen", "máscara"}},
        {24, {24, "Avance lento de la búsqueda de origen", "mm/min"}},
        {25, {25, "Avance rápido de la búsqueda de origen", "mm/min"}},
        {26, {26, "Antirrebote de los finales de carrera", "ms"}},
        {27, {27, "Retroceso tras el final de carrera", "mm"}},
        {30, {30, "Velocidad máxima del husillo (S máxima)", "RPM"}},
        {31, {31, "Velocidad mínima del husillo", "RPM"}},
        {32, {32, "Modo láser", "sí/no"}},
        {100, {100, "Pasos por mm en X", "pasos/mm"}},
        {101, {101, "Pasos por mm en Y", "pasos/mm"}},
        {102, {102, "Pasos por mm en Z", "pasos/mm"}},
        {110, {110, "Velocidad máxima en X", "mm/min"}},
        {111, {111, "Velocidad máxima en Y", "mm/min"}},
        {112, {112, "Velocidad máxima en Z", "mm/min"}},
        {120, {120, "Aceleración en X", "mm/s²"}},
        {121, {121, "Aceleración en Y", "mm/s²"}},
        {122, {122, "Aceleración en Z", "mm/s²"}},
        {130, {130, "Recorrido máximo en X", "mm"}},
        {131, {131, "Recorrido máximo en Y", "mm"}},
        {132, {132, "Recorrido máximo en Z", "mm"}},
    };
    return s;
}

SettingInfo settingInfo(int id)
{
    const auto &s = knownSettings();
    const auto it = s.find(id);
    return it == s.end() ? SettingInfo{} : it->second;
}

bool parseSetting(const std::string &raw, int &id, double &value)
{
    const std::string l = trim(raw);
    if (classify(l) != LineKind::Setting)
        return false;
    const auto eq = l.find('=');
    const std::string key = l.substr(1, eq - 1);
    std::string val = l.substr(eq + 1);
    // Algunas versiones añaden una descripción: «$0=10 (step pulse, usec)»
    const auto sp = val.find(' ');
    if (sp != std::string::npos)
        val = val.substr(0, sp);
    for (char c : key)
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
    id = std::atoi(key.c_str());
    return toDouble(val, value);
}

bool parseCoordinate(const std::string &raw, std::string &name, double v[3], int &count)
{
    const std::string l = trim(raw);
    if (l.size() < 4 || l.front() != '[' || l.back() != ']')
        return false;
    const auto colon = l.find(':');
    if (colon == std::string::npos)
        return false;
    name = l.substr(1, colon - 1);
    std::string val = l.substr(colon + 1, l.size() - colon - 2);
    // [PRB:x,y,z:1]
    const auto second = val.find(':');
    if (second != std::string::npos)
        val = val.substr(0, second);
    return readTriple(val, v, count);
}

std::string cleanLine(const std::string &line)
{
    std::string code;
    int paren = 0;
    for (char c : line) {
        if (c == '(')
            ++paren;
        else if (c == ')')
            paren = std::max(0, paren - 1);
        else if (c == ';' && !paren)
            break;
        else if (!paren && c != '\r' && c != '\n')
            code.push_back(c);
    }
    return trim(code);
}

bool isMotion(const std::string &raw)
{
    std::string l = cleanLine(raw);
    std::transform(l.begin(), l.end(), l.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    if (l.rfind("$J=", 0) == 0 || l == "$H" || l.rfind("$H", 0) == 0)
        return true;
    if (!l.empty() && l[0] == '$')
        return false;
    // Busca G0/G1/G2/G3/G38 como palabra (no G10, G17, G20…) o ejes con movimiento modal
    for (size_t i = 0; i < l.size(); ++i) {
        if (l[i] != 'G')
            continue;
        size_t j = i + 1;
        while (j < l.size() && l[j] == ' ')
            ++j;
        std::string num;
        while (j < l.size() && (std::isdigit(static_cast<unsigned char>(l[j])) || l[j] == '.'))
            num.push_back(l[j++]);
        double g = 0;
        if (!toDouble(num, g))
            continue;
        if (g == 0 || g == 1 || g == 2 || g == 3 || (g >= 38.15 && g <= 38.55) || g == 28 || g == 30)
            return true;
    }
    // Sin G de movimiento, una línea con ejes usa el modo activo (normalmente G0/G1)
    if (l.find("G10") != std::string::npos || l.find("G92") != std::string::npos || l.find("G4") != std::string::npos)
        return false;
    for (char c : {'X', 'Y', 'Z'})
        if (l.find(c) != std::string::npos)
            return true;
    return false;
}

} // namespace adza::grbl
