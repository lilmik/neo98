// SPDX-License-Identifier: GPL-2.0-or-later
// Synthetic events only. The parser and time state are those used by MCI.
#include "../src/smf_timeline.h"
#include <cassert>
#include <cstdio>

int main()
{
    // Format 1, 96 ticks per quarter. The tempo track changes from the
    // default at tick 96, and the MIDI track ends later than its last event.
    const unsigned char file[] = {
        'M','T','h','d', 0,0,0,6, 0,1, 0,2, 0,96,
        'M','T','r','k', 0,0,0,11,
        96,0xff,0x51,3,0x03,0xd0,0x90, // 250,000 us per quarter
        0,0xff,0x2f,0,
        'M','T','r','k', 0,0,0,18,
        0,0xc0,13,                     // program
        48,0x90,69,100,                 // isolated A4 on
        96,69,0,                        // running status: A4 off
        48,0xb0,7,90,                   // channel volume
        96,0xff,0x2f,0                  // silent tail
    };
    Smf::Event events[8];
    unsigned count = 0;
    Smf::Time duration = 0;
    assert(Smf::Parse(file, sizeof file, events, 8, count, duration) == Smf::ParseResult::Ok);
    assert(count == 4);
    assert(events[0].time == 0 && events[0].event == 0x0dc0);
    assert(events[1].time == 250000 && events[1].event == 0x644590);
    assert(events[2].time == 625000 && events[2].event == 0x004590);
    assert(events[3].time == 750000 && events[3].event == 0x5a07b0);
    assert(duration == 1000000);

    // A legacy saved media slot contains the raw file and four-byte-aligned
    // tick records, including a tempo event in the old cursor. Reparse the
    // original prefix, convert the old range and count only channel events.
    alignas(Smf::Event) unsigned char slot[256];
    std::memset(slot, 0xa5, sizeof slot);
    std::memcpy(slot, file, sizeof file);
    const unsigned old_offset = (sizeof file + 3) & ~3u;
    unsigned offset = old_offset;
    Smf::LegacyCursor legacy{120, 192, 3, 5};
    assert(Smf::ParseInSlot(slot, sizeof slot, old_offset, offset, count, duration, &legacy) == Smf::ParseResult::Ok);
    assert(offset % alignof(Smf::Event) == 0 && offset > old_offset);
    assert(!std::memcmp(slot, file, sizeof file));
    assert(legacy.Compatible() && legacy.channel_next == 2);
    assert(legacy.position == 562500 && legacy.target == 750000);
    const auto *rebuilt = reinterpret_cast<const Smf::Event *>(slot + offset);
    assert(count == 4 && rebuilt[2].time == 625000 && duration == 1000000);

    Smf::LegacyCursor invalid_cursor{400, 500, 6, 5};
    assert(Smf::ParseInSlot(slot, sizeof slot, old_offset, offset, count, duration, &invalid_cursor) == Smf::ParseResult::Ok);
    assert(!invalid_cursor.Compatible());
    assert(invalid_cursor.position == duration && invalid_cursor.target == duration);
    assert(Smf::ParseInSlot(slot, sizeof slot, sizeof slot + 1, offset, count, duration) == Smf::ParseResult::InvalidFile);
    assert(Smf::ParseInSlot(slot, old_offset, old_offset, offset, count, duration) == Smf::ParseResult::OutOfMemory);

    // A timer pass crossing the tempo change still reaches the same absolute
    // event times. A pass with no channel events does not shorten the tail.
    Smf::Playback playback;
    playback.duration = duration;
    playback.Begin(0, duration, 100);
    playback.Advance(624999 + 100);
    assert(events[1].time <= playback.position && events[2].time > playback.position);
    playback.Advance(625000 + 100);
    assert(events[2].time == playback.position);
    playback.Advance(900000 + 100);
    assert(events[3].time < playback.position && !playback.Finished());
    playback.Advance(1000000 + 100);
    assert(playback.Finished() && playback.DefaultStart() == 0);
    playback.Seek(duration);
    assert(playback.DefaultStart() == duration);

    // Play the same file for a second pass, from and to MCI millisecond
    // positions. A long scheduling delay cannot dispatch beyond the target.
    playback.Begin(500000, playback.EndAtMilliseconds(700), 2000000);
    playback.Advance(4500000);
    assert(playback.Finished() && playback.position == 700000);
    assert(events[3].time > playback.position && playback.DefaultStart() == 700000);
    playback.Begin(0, duration, 5000000);
    playback.Advance(5250000);
    assert(events[1].time == playback.position);
    playback.last = 8000000; // Resume from pause without advancing its clock.
    playback.Advance(8000001);
    assert(playback.position == 250001);
    playback.duration = 1000123;
    assert(playback.EndAtMilliseconds(1000) == 1000123);

    // Preserve fractional microseconds across many deltas. In SMPTE files
    // tempo meta-events do not change the timebase, including 29.97 fps.
    Smf::Timeline ppqn(97);
    for (unsigned tick = 1; tick <= 970; ++tick) ppqn.AdvanceTo(tick);
    assert(ppqn.Position() == 5000000);
    Smf::Timeline smpte(0xe328); // -29 frames/second, 40 ticks/frame
    assert(smpte.Valid());
    smpte.SetTempo(250000);
    assert(smpte.AdvanceTo(1200000) == 1001000000);
    assert(!Smf::Timeline(0xe328 & 0xff00).Valid());
    assert(Smf::Parse(file, sizeof file, events, 2, count, duration) == Smf::ParseResult::OutOfMemory);
    assert(Smf::Parse(file, sizeof file - 1, events, 8, count, duration) == Smf::ParseResult::InvalidFile);
    std::puts("SMF merged tempo, running status, exact timing, EOT, range, replay, legacy slot and SMPTE passed");
}
