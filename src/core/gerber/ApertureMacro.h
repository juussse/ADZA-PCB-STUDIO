// SPDX-License-Identifier: MIT
// Macros de apertura Gerber (%AM): definición, expresiones y evaluación.
#pragma once

#include "../Diagnostics.h"
#include "../geometry/Geometry.h"

#include <map>
#include <string>
#include <vector>

namespace adza::gerber {

struct MacroStatement {
    enum class Kind { Comment, Assignment, Primitive };
    Kind kind = Kind::Comment;
    int variable = 0;                ///< Assignment: índice n de $n
    std::string expression;          ///< Assignment: expresión
    int code = 0;                    ///< Primitive: código (1, 4, 5, 6, 7, 20, 21, 22, 2)
    std::vector<std::string> args;   ///< Primitive: expresiones de sus parámetros
};

struct ApertureMacro {
    std::string name;
    std::vector<MacroStatement> statements;
    int line = 0;
};

/// Construye una macro a partir de las palabras de un bloque %AM...%.
/// words[0] = "AM<nombre>", el resto son las sentencias (sin '*').
ApertureMacro parseApertureMacro(const std::vector<std::string> &words, int line,
                                 Diagnostics &diag);

/// Evalúa una expresión aritmética de macro (+, -, x/X, /, paréntesis, $n).
/// `ok` se pone a false si la expresión no es válida.
double evaluateMacroExpression(const std::string &expr, const std::map<int, double> &vars,
                               bool &ok);

/// Genera la forma de la apertura (en unidades del archivo, centrada en el
/// origen de la macro) para los parámetros dados.
geo::Paths evaluateApertureMacro(const ApertureMacro &macro, const std::vector<double> &params,
                                 double arcTolerance, Diagnostics &diag, int line);

} // namespace adza::gerber
