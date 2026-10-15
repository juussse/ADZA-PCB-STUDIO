// SPDX-License-Identifier: MIT
#include "GrblStreamer.h"

namespace adza::grbl {

void Streamer::push(const std::string &line, long long tag)
{
    queue_.push_back({line, tag});
}

bool Streamer::wouldSendNow(int length) const
{
    return queue_.empty() && (used_ + length + 1 <= rx_ || flight_.empty());
}

std::vector<Streamer::Item> Streamer::take()
{
    std::vector<Item> out;
    while (!queue_.empty()) {
        const int len = static_cast<int>(queue_.front().line.size()) + 1;
        if (used_ + len > rx_ && !flight_.empty())
            break;
        used_ += len;
        flight_.push_back(queue_.front());
        out.push_back(queue_.front());
        queue_.pop_front();
    }
    return out;
}

std::optional<Streamer::Item> Streamer::acknowledge()
{
    if (flight_.empty())
        return std::nullopt;
    Item it = flight_.front();
    flight_.pop_front();
    used_ -= static_cast<int>(it.line.size()) + 1;
    if (used_ < 0)
        used_ = 0;
    return it;
}

std::vector<Streamer::Item> Streamer::clear()
{
    std::vector<Item> out(flight_.begin(), flight_.end());
    out.insert(out.end(), queue_.begin(), queue_.end());
    flight_.clear();
    queue_.clear();
    used_ = 0;
    return out;
}

} // namespace adza::grbl
