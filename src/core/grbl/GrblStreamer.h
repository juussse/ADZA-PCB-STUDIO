// SPDX-License-Identifier: MIT
// Envío de líneas a GRBL por «conteo de caracteres» (el método recomendado
// por GRBL): se mandan tantas líneas como quepan en su búfer serie de 128
// bytes y cada «ok» o «error» libera los bytes de la línea más antigua.
// Mantiene el planificador de la máquina lleno sin desbordar el búfer.
#pragma once

#include <deque>
#include <optional>
#include <string>
#include <vector>

namespace adza::grbl {

class Streamer {
public:
    struct Item {
        std::string line;   ///< sin salto de línea
        long long tag = -1; ///< identificador del que la pidió
    };

    explicit Streamer(int rxBufferSize = 128) : rx_(rxBufferSize) {}

    /// Pone una línea en la cola de envío.
    void push(const std::string &line, long long tag = -1);
    /// Líneas que caben ahora en el búfer de GRBL (pasan a «en vuelo»). Una
    /// línea más larga que el búfer solo sale con el búfer vacío.
    std::vector<Item> take();
    /// GRBL respondió «ok» o «error» a la línea más antigua en vuelo.
    std::optional<Item> acknowledge();

    /// Bytes ocupados ahora en el búfer de GRBL (líneas en vuelo + saltos de línea).
    int bytesInFlight() const { return used_; }
    int capacity() const { return rx_; }
    size_t queued() const { return queue_.size(); }
    size_t inFlight() const { return flight_.size(); }
    bool idle() const { return queue_.empty() && flight_.empty(); }
    /// ¿Saldría ya una línea de `length` caracteres si se pusiera ahora?
    bool wouldSendNow(int length) const;
    /// Olvida todo (tras un reinicio de GRBL). Devuelve lo que estaba pendiente,
    /// primero lo que ya se había enviado.
    std::vector<Item> clear();

private:
    int rx_;
    int used_ = 0;
    std::deque<Item> queue_, flight_;
};

} // namespace adza::grbl
