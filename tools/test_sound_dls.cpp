// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/sound_dls.h"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>

namespace
{
using Bytes = std::vector<uint8_t>;

void Word(Bytes &out, unsigned value)
{
    out.push_back(uint8_t(value));
    out.push_back(uint8_t(value >> 8));
}
void Dword(Bytes &out, uint32_t value)
{
    Word(out, value);
    Word(out, value >> 16);
}
void Append(Bytes &out, const Bytes &data)
{
    out.insert(out.end(), data.begin(), data.end());
}
void Tag(Bytes &out, const char *tag)
{
    out.insert(out.end(), tag, tag + 4);
}
Bytes Words(std::initializer_list<unsigned> values)
{
    Bytes out;
    for (unsigned value : values) Word(out, value);
    return out;
}
Bytes Dwords(std::initializer_list<uint32_t> values)
{
    Bytes out;
    for (uint32_t value : values) Dword(out, value);
    return out;
}
Bytes Chunk(const char *id, const Bytes &data)
{
    Bytes out;
    Tag(out, id);
    Dword(out, uint32_t(data.size()));
    Append(out, data);
    if (data.size() & 1) out.push_back(0);
    return out;
}
Bytes List(const char *type, const std::initializer_list<Bytes> &chunks, const char *id = "LIST")
{
    Bytes data;
    Tag(data, type);
    for (const auto &chunk : chunks) Append(data, chunk);
    return Chunk(id, data);
}
Bytes Sample(unsigned root, int fine, int centibels, unsigned start, unsigned length)
{
    Bytes sample = Dwords({20});
    Append(sample, Words({root, unsigned(fine)}));
    Append(sample, Dwords({uint32_t(centibels * 65536), 0, length ? 1u : 0u}));
    if (length) Append(sample, Dwords({16, 0, start, length}));
    return Chunk("wsmp", sample);
}
Bytes Wave(unsigned channels, unsigned rate, const Bytes &pcm)
{
    Bytes format = Words({1, channels});
    Append(format, Dwords({rate, rate * channels * 2}));
    Append(format, Words({channels * 2, 16}));
    return List("wave", {Chunk("fmt ", format), Sample(64, -15, -20, 1, 2),
                         Chunk("data", pcm), Chunk("JUNK", {0})});
}
struct Connection
{
    unsigned source, destination;
    int32_t scale;
};
Bytes Art(std::initializer_list<Connection> connections)
{
    Bytes data = Dwords({8, uint32_t(connections.size())});
    for (const auto &connection : connections)
    {
        Append(data, Words({connection.source, 0, connection.destination, 0}));
        Dword(data, uint32_t(connection.scale));
    }
    return List("lart", {Chunk("art1", data)});
}
Bytes Region(unsigned key_low, unsigned key_high, unsigned velocity_low, unsigned velocity_high,
             unsigned cue, bool override_sample = false, unsigned loop_length = 2)
{
    const Bytes header = Chunk("rgnh", Words({key_low, key_high, velocity_low, velocity_high, 0, 3}));
    Bytes link = Words({0, 0});
    Append(link, Dwords({1, cue}));
    const Bytes wave_link = Chunk("wlnk", link);
    if (!override_sample) return List("rgn ", {header, wave_link});
    const Bytes sample = Sample(60, 12, 0, 1, loop_length);
    const Bytes art = Art({{0, 0x0207, 0}, {0, 4, -250 * 65536}});
    return List("rgn ", {header, wave_link, sample, art});
}
Bytes Instrument(unsigned bank, unsigned program, const std::initializer_list<Bytes> &regions)
{
    const Bytes header = Chunk("insh", Dwords({uint32_t(regions.size()), bank, program}));
    const Bytes art = Art({{0, 0x0206, -1200 * 65536}, {0, 0x0207, 1200 * 65536},
                           {0, 0x0209, -2400 * 65536}, {0, 0x020a, 600 * 65536},
                           {0, 0x030a, INT32_MIN}, {0, 0x030b, -1200 * 65536},
                           {0, 0x030d, -2400 * 65536}, {0, 0x030e, 500 * 65536},
                           {5, 3, 100 * 65536}, {0, 4, 125 * 65536},
                           {2, 0x0206, -4800 * 65536}, {3, 0x0207, 2400 * 65536}});
    return List("ins ", {header, List("lrgn", regions), art});
}
Bytes Fixture(bool invalid_cue = false, bool invalid_loop = false, bool invalid_range = false,
              bool invalid_offset = false)
{
    // Four synthesized mono samples and three synthesized stereo frames.
    const Bytes wave1 = Wave(1, 22050, Words({0, 0x8000, 32767, 1}));
    const Bytes wave2 = Wave(2, 44100, Words({10, 20, 30, 40, 50, 60}));
    // A reordered cue table proves a region locator is not the wave ordinal.
    const Bytes table = Chunk("ptbl", Dwords({8, 2, uint32_t(wave1.size()) + (invalid_offset ? 1u : 0u), 0}));
    const Bytes melodic = Instrument(0, 0,
        {Region(0, 127, 0, 63, 1), Region(0, invalid_range ? 128 : 127, 64, 127,
        invalid_cue ? 2 : 0, true, invalid_loop ? 4 : 2)});
    const Bytes variation = Instrument(0x800, 0, {Region(0, 127, 0, 127, 0)});
    const Bytes drum = Instrument(0x80000000u, 0, {Region(36, 36, 0, 127, 1)});
    const Bytes instruments = List("lins", {drum, variation, melodic});
    return List("DLS ", {instruments, Chunk("colh", Dwords({3})), table,
                          List("wvpl", {wave1, wave2})}, "RIFF");
}

void TestFixture()
{
    Sound::DlsBank bank;
    assert(!bank.Ready() && !bank.Select(0, 60, 64));
    const Bytes fixture = Fixture();
    assert(bank.Load(fixture) && bank.Ready());
    const Sound::DlsRegion *low = bank.Select(0, 60, 40);
    assert(low);
    assert(low->sample_rate == 22050 && low->channels == 1 && low->frames == 4);
    assert(low->Sample(0) == 0 && low->Sample(1) == -32768 && low->Sample(2) == 32767);
    assert(low->Sample(4) == 0 && low->Sample(2, 1) == 0);
    assert(low->loop_start == 1 && low->loop_length == 2);
    assert(low->root_note == 64 && low->fine_tune == -15);
    assert(low->gain_q16 >= 52050 && low->gain_q16 <= 52060);
    assert(low->attack_ms == 500 && low->decay_ms == 2000 && low->release_ms == 250);
    assert(low->sustain_q16 == 39321 && low->pan == 125);
    assert(low->pitch_attack_ms == 0 && low->pitch_decay_ms == 500 && low->pitch_release_ms == 250);
    assert(low->pitch_sustain_q16 == 32768 && low->pitch_depth_cents == 100);
    assert(low->attack_velocity_timecents == -4800 && low->decay_key_timecents == 2400);

    const Sound::DlsRegion *high = bank.Select(0, 60, 64);
    assert(high && high != low);
    assert(high->sample_rate == 44100 && high->channels == 2 && high->frames == 3);
    assert(high->Sample(1) == 30 && high->Sample(2, 1) == 60);
    assert(high->root_note == 60 && high->fine_tune == 12 && high->gain_q16 == 65536);
    assert(high->loop_start == 1 && high->loop_length == 2 && high->key_group == 3);
    assert(high->decay_ms == 1000 && high->pan == -250 && high->attack_ms == 500);

    const auto *variation = bank.Select(0, 60, 40, false, 8 << 7);
    assert(variation && variation->sample_rate == 44100);
    assert(bank.Select(0, 60, 40, false, 3 << 7) == low);
    const auto *drum = bank.Select(0, 36, 110, true);
    assert(drum && drum->sample_rate == 22050);
    assert(bank.Select(8, 36, 110, true) == drum);
    assert(!bank.Select(0, 35, 110, true) && !bank.Select(1, 60, 110));
    assert(!bank.Select(128, 60, 110) && !bank.Select(0, 128, 110) &&
           !bank.Select(0, 60, 128) && !bank.Select(0, 60, 110, false, 16384));

    for (size_t i = 0; i < fixture.size(); ++i)
    {
        assert(!bank.Load(Bytes(fixture.begin(), fixture.begin() + i)));
        assert(!bank.Ready() && !bank.Select(0, 60, 64));
    }
    assert(!bank.Load(Fixture(true, false, false, false)));  // bad wave reference
    assert(!bank.Load(Fixture(false, true, false, false)));  // loop beyond end
    assert(!bank.Load(Fixture(false, false, true, false)));  // bad key range
    assert(!bank.Load(Fixture(false, false, false, true)));  // cue points into a chunk
    assert(bank.Load(fixture) && bank.Ready());
}

void TestInstalledBank(const char *path)
{
    std::ifstream file(path, std::ios::binary);
    assert(file);
    Bytes bytes((std::istreambuf_iterator<char>(file)), {});
    Sound::DlsBank bank;
    assert(bank.Load(std::move(bytes)));
    unsigned selected = 0, drums = 0;
    for (unsigned program = 0; program < 128; ++program)
        for (unsigned key = 0; key < 128; ++key)
            for (unsigned velocity : {1u, 127u})
            {
                const auto *region = bank.Select(program, key, velocity);
                assert(region && region->pcm && region->frames && region->sample_rate);
                assert(!region->loop_length || region->loop_length <= region->frames - region->loop_start);
                ++selected;
            }
    for (unsigned kit : {0u, 8u, 16u, 24u, 25u, 32u, 40u, 48u, 56u})
        for (unsigned key = 35; key <= 81; ++key)
        {
            const auto *region = bank.Select(kit, key, 100, true);
            assert(region && region->frames);
            ++drums;
        }
    std::printf("Installed DLS: %u melodic and %u percussion selections passed.\n", selected, drums);
}
} // namespace

int main(int argc, char **argv)
{
    TestFixture();
    std::puts("Synthetic DLS fixture and malformed inputs passed.");
    if (argc > 1) TestInstalledBank(argv[1]);
}
