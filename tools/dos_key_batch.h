// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstddef>

namespace DosKeyBatch {
// The DOS core samples held keys once per frame. Keep chords together, but
// expose both edges of a tap (and the gap before a re-press) in FIFO order.
template<class Events>
std::size_t count(const Events &events, std::size_t limit, bool graphics)
{
    const auto size = events.size() < limit ? events.size() : limit;
    if (graphics)
        for (std::size_t i = 1; i < size; ++i)
            for (std::size_t j = 0; j < i; ++j)
                if (events[i].key == events[j].key && events[i].down != events[j].down)
                    return i;
    return size;
}
}
