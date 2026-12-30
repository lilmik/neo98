// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <cstdint>
#include <cstring>

namespace Smf
{
using Time = uint64_t;

// Convert merged, ascending SMF ticks to absolute microseconds. Keep the
// numerator across events so even a long file of fractional ticks cannot drift.
class Timeline
{
  public:
    explicit Timeline(unsigned division) : denominator(division)
    {
        if (!(division & 0x8000)) return;
        const unsigned frames = 256 - (division >> 8);
        const unsigned subframes = division & 0xff;
        fixed_rate = true;
        denominator = 0;
        if (frames == 29)
        {
            denominator = 30000 * subframes;
            numerator_per_tick = 1001000000;
        }
        else if (frames == 24 || frames == 25 || frames == 30)
        {
            denominator = frames * subframes;
            numerator_per_tick = 1000000;
        }
    }

    bool Valid() const { return denominator != 0; }

    Time AdvanceTo(unsigned tick)
    {
        numerator += Time(tick - previous_tick) * numerator_per_tick;
        previous_tick = tick;
        return Position();
    }

    void SetTempo(unsigned tempo)
    {
        if (!fixed_rate && tempo) numerator_per_tick = tempo;
    }

    Time Position() const { return numerator / denominator; }

  private:
    Time numerator = 0;
    unsigned previous_tick = 0;
    unsigned numerator_per_tick = 500000;
    unsigned denominator;
    bool fixed_rate = false;
};

// The media slot is also saved as bytes, so keep its record layout stable.
struct alignas(8) Event
{
    Time time;
    unsigned event;
};
enum class ParseResult { Ok, InvalidFile, OutOfMemory };

// The old sequencer stored a cursor over both channel and tempo events, along
// with tick positions. Translate those while walking the same original SMF.
struct LegacyCursor
{
    Time tick;
    unsigned target_tick, next, events;
    Time position = ~Time(0), target = ~Time(0);
    unsigned read = 0, channel_next = 0;

    void BeforeTick(const Timeline &timeline, unsigned at)
    {
        if (position == ~Time(0) && tick <= at)
        {
            auto copy = timeline;
            position = copy.AdvanceTo((unsigned)tick);
        }
        if (target == ~Time(0) && target_tick <= at)
        {
            auto copy = timeline;
            target = copy.AdvanceTo(target_tick);
        }
    }

    void ReadEvent(bool channel)
    {
        if (read < next && channel) ++channel_next;
        ++read;
    }

    void Finish(Time duration)
    {
        if (position == ~Time(0)) position = duration;
        if (target == ~Time(0)) target = duration;
    }

    bool Compatible() const { return next <= events && read == events; }
};

// The variable length number of a standard MIDI file.
inline unsigned ReadVariable(const unsigned char *bytes, unsigned length, unsigned &at)
{
    unsigned value = 0;
    for (unsigned i = 0; i < 4 && at < length; ++i)
    {
        const unsigned byte = bytes[at++];
        value = (value << 7) | (byte & 0x7f);
        if (!(byte & 0x80)) break;
    }
    return value;
}

// Merge the tracks in time order and stamp channel events with microseconds.
// The caller owns the event storage and the input must not overlap it.
inline ParseResult Parse(const unsigned char *bytes, unsigned length, Event *out, unsigned room,
                         unsigned &written, Time &duration, LegacyCursor *legacy = nullptr)
{
    written = 0;
    duration = 0;
    const auto big16 = [&](unsigned at) { return (unsigned)bytes[at] << 8 | bytes[at + 1]; };
    const auto big32 = [&](unsigned at) {
        return (unsigned)bytes[at] << 24 | (unsigned)bytes[at + 1] << 16 |
               (unsigned)bytes[at + 2] << 8 | bytes[at + 3];
    };
    unsigned start = 0;
    // An RMID file is a RIFF with the whole MIDI file in its "data" chunk.
    if (length > 20 && !memcmp(bytes, "RIFF", 4) && !memcmp(bytes + 8, "RMID", 4)) start = 20;
    if (length < start + 22 || memcmp(bytes + start, "MThd", 4)) return ParseResult::InvalidFile;
    const unsigned header = big32(start + 4);
    if (header < 6 || header > length - start - 8) return ParseResult::InvalidFile;
    const unsigned tracks = big16(start + 10);
    const unsigned division = big16(start + 12);
    Smf::Timeline timeline(division);
    if (!timeline.Valid() || !tracks || tracks > 64) return ParseResult::InvalidFile;
    // One cursor per track: where it stands, the tick of its next event and
    // the running status it carries.
    struct Cursor { unsigned at, end, tick, status; bool live; };
    Cursor cursors[64];
    unsigned count = 0, at = start + 8 + header;
    while (count < tracks && at <= length - 8 && !memcmp(bytes + at, "MTrk", 4))
    {
        unsigned size = big32(at + 4);
        if (size > length - at - 8) return ParseResult::InvalidFile;
        Cursor &cursor = cursors[count++];
        cursor.at = at + 8;
        cursor.end = at + 8 + size;
        cursor.status = 0;
        cursor.live = true;
        cursor.tick = ReadVariable(bytes, cursor.end, cursor.at);
        at = cursor.end;
    }
    if (count != tracks) return ParseResult::InvalidFile;
    while (true)
    {
        unsigned pick = 64, best = 0;
        for (unsigned i = 0; i < count; ++i)
        {
            if (!cursors[i].live || cursors[i].at >= cursors[i].end) continue;
            if (pick == 64 || cursors[i].tick < best) { pick = i; best = cursors[i].tick; }
        }
        if (pick == 64) break;
        Cursor &cursor = cursors[pick];
        if (legacy) legacy->BeforeTick(timeline, cursor.tick);
        const Smf::Time time = timeline.AdvanceTo(cursor.tick);
        unsigned status = bytes[cursor.at];
        if (status & 0x80) ++cursor.at;
        else status = cursor.status;
        if (status < 0x80) { cursor.live = false; continue; }
        if (status == 0xff)
        {
            const unsigned kind = cursor.at < cursor.end ? bytes[cursor.at++] : 0x2f;
            const unsigned size = ReadVariable(bytes, cursor.end, cursor.at);
            if (kind == 0x51 && size == 3 && cursor.at + 3 <= cursor.end)
            {
                if (legacy) legacy->ReadEvent(false);
                timeline.SetTempo(((unsigned)bytes[cursor.at] << 16) |
                                  ((unsigned)bytes[cursor.at + 1] << 8) |
                                  bytes[cursor.at + 2]);
            }
            if (size > cursor.end - cursor.at) return ParseResult::InvalidFile;
            cursor.at += size;
            if (kind == 0x2f) cursor.live = false;
        }
        else if (status == 0xf0 || status == 0xf7)
        {
            const unsigned size = ReadVariable(bytes, cursor.end, cursor.at);
            if (size > cursor.end - cursor.at) return ParseResult::InvalidFile;
            cursor.at += size;
        }
        else
        {
            cursor.status = status;
            const unsigned kind = status & 0xf0;
            const unsigned wanted = (kind == 0xc0 || kind == 0xd0) ? 1u : 2u;
            if (cursor.at + wanted > cursor.end) { cursor.live = false; continue; }
            unsigned message = status;
            message |= (unsigned)bytes[cursor.at++] << 8;
            if (wanted == 2) message |= (unsigned)bytes[cursor.at++] << 16;
            if (written == room) return ParseResult::OutOfMemory;
            out[written++] = Event{time, message};
            if (legacy) legacy->ReadEvent(true);
        }
        if (cursor.at < cursor.end)
        {
            unsigned delta = ReadVariable(bytes, cursor.end, cursor.at);
            if (delta > ~0u - cursor.tick) return ParseResult::InvalidFile;
            cursor.tick += delta;
        }
        else cursor.live = false;
    }
    // Include the end-of-track delta even where the final MIDI message is
    // earlier: its silent tail is part of the file's playback duration.
    duration = timeline.Position();
    if (legacy) legacy->Finish(duration);
    return ParseResult::Ok;
}

// Store the parsed events behind the original file in the caller's aligned
// media slot. In an old saved slot, length is its four-byte-aligned offset,
// which bounds the retained input and excludes the old event records.
inline ParseResult ParseInSlot(unsigned char *bytes, unsigned capacity, unsigned length,
                               unsigned &offset, unsigned &written, Time &duration,
                               LegacyCursor *legacy = nullptr)
{
    if (length > capacity) return ParseResult::InvalidFile;
    const unsigned padding = (alignof(Event) - length % alignof(Event)) % alignof(Event);
    if (padding > capacity - length) return ParseResult::OutOfMemory;
    const unsigned base = length + padding;
    const auto result = Parse(bytes, length, reinterpret_cast<Event *>(bytes + base),
                              (capacity - base) / sizeof(Event), written, duration, legacy);
    if (result == ParseResult::Ok) offset = base;
    return result;
}

// MCI's public time format is milliseconds; event dispatch uses microseconds.
// Limit elapsed time at the requested end before delivering any events.
struct Playback
{
    Time position = 0, target = 0, duration = 0, last = 0;
    bool completed = false;

    Time DefaultStart() const { return completed && position == duration ? 0 : position; }
    Time EndAtMilliseconds(unsigned milliseconds) const
    {
        return milliseconds >= duration / 1000 ? duration : Time(milliseconds) * 1000;
    }
    void Begin(Time from, Time to, Time now)
    {
        position = from;
        target = to;
        last = now;
        completed = false;
    }

    void Seek(Time to)
    {
        position = to;
        completed = false;
    }

    void Advance(Time now)
    {
        const Time elapsed = now >= last ? now - last : 0;
        last = now;
        if (position < target)
            position += elapsed < target - position ? elapsed : target - position;
        completed = Finished();
    }

    bool Finished() const { return position >= target; }
};
} // namespace Smf
