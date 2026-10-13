// SPDX-License-Identifier: MIT
#pragma once

#include <string>
#include <vector>

namespace adza {

enum class Severity { Info, Warning, Error };

/// Mensaje de diagnóstico producido al importar o validar.
struct Diagnostic {
    Severity severity = Severity::Info;
    int line = 0;               ///< Línea del archivo de origen (0 = no aplica)
    std::string message;        ///< Texto en español, apto para mostrar al usuario
};

using Diagnostics = std::vector<Diagnostic>;

inline bool hasErrors(const Diagnostics &d)
{
    for (const auto &x : d)
        if (x.severity == Severity::Error)
            return true;
    return false;
}

} // namespace adza
