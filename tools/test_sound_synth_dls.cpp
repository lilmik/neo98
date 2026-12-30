// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/sound_synth.h"
#include "../src/sound.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

namespace
{
using Bytes = std::vector<uint8_t>;
using PCM = std::vector<short>;

void Append(Bytes &out, const Bytes &bytes) { out.insert(out.end(), bytes.begin(), bytes.end()); }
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
Bytes Words(std::initializer_list<unsigned> values)
{
    Bytes out;
    for (unsigned value : values) Word(out, value);
    return out;
}
Bytes Dwords(std::initializer_list<uint32_t> values)
{
    Bytes out;
    for (unsigned value : values) Dword(out, value);
    return out;
}
Bytes Chunk(const char *id, const Bytes &data)
{
    Bytes out(id, id + 4);
    Dword(out, uint32_t(data.size()));
    Append(out, data);
    if (data.size() & 1) out.push_back(0);
    return out;
}
Bytes List(const char *type, std::initializer_list<Bytes> chunks, const char *id = "LIST")
{
    Bytes data(type, type + 4);
    for (const auto &chunk : chunks) Append(data, chunk);
    return Chunk(id, data);
}
Bytes Wave(unsigned rate, unsigned root, unsigned loop_start, unsigned loop_length, const PCM &pcm)
{
    Bytes format = Words({1, 1});
    Append(format, Dwords({rate, rate * 2}));
    Append(format, Words({2, 16}));
    Bytes sample = Dwords({20});
    Append(sample, Words({root, 0}));
    Append(sample, Dwords({0, 0, loop_length ? 1u : 0u}));
    if (loop_length) Append(sample, Dwords({16, 0, loop_start, loop_length}));
    Bytes data;
    for (short value : pcm) Word(data, uint16_t(value));
    return List("wave", {Chunk("fmt ", format), Chunk("wsmp", sample), Chunk("data", data)});
}
Bytes Region(unsigned low, unsigned high, unsigned cue, unsigned key_group = 0)
{
    Bytes link = Words({0, 0});
    Append(link, Dwords({1, cue}));
    return List("rgn ", {Chunk("rgnh", Words({low, high, 0, 127, 0, key_group})), Chunk("wlnk", link)});
}
Bytes Instrument(unsigned bank, unsigned program, std::initializer_list<Bytes> regions)
{
    // A half-second release; the other volume envelope stages use defaults.
    Bytes art = Dwords({8, 1});
    Append(art, Words({0, 0, 0x0209, 0}));
    Dword(art, uint32_t(-1200 * 65536));
    return List("ins ", {Chunk("insh", Dwords({uint32_t(regions.size()), bank, program})),
                         List("lrgn", regions), List("lart", {Chunk("art1", art)})});
}
Bytes Fixture()
{
    const Bytes melody = Wave(22050, 60, 2, 4, {0, 4000, 8000, -4000, 16000, -12000, 1000});
    const Bytes drum = Wave(44100, 36, 0, 0, {20000, 12000, -16000, 1000});
    const Bytes variant = Wave(44100, 60, 0, 2, {-18000, 18000});
    const Bytes table = Chunk("ptbl", Dwords({8, 3, 0, uint32_t(melody.size()),
                                              uint32_t(melody.size() + drum.size())}));
    const Bytes instruments = List("lins", {
        Instrument(0, 0, {Region(0, 127, 0)}),
        Instrument(0x800, 0, {Region(0, 127, 2)}),
        Instrument(0x80000000u, 0, {Region(36, 36, 1, 1), Region(37, 37, 1, 1)})
    });
    return List("DLS ", {Chunk("colh", Dwords({3})), table, instruments,
                          List("wvpl", {melody, drum, variant})}, "RIFF");
}

unsigned Message(unsigned status, unsigned a = 0, unsigned b = 0)
{
    return status | a << 8 | b << 16;
}
PCM Render(Sound::Synth &synth, unsigned frames)
{
    PCM out(frames * Sound::OutputChannels);
    synth.Render(out.data(), frames);
    return out;
}
bool Audible(const PCM &samples)
{
    return std::any_of(samples.begin(), samples.end(), [](short sample) { return sample != 0; });
}
PCM Note(Sound::Synth &synth, unsigned key, unsigned program = 0, unsigned channel = 0,
         unsigned frames = 256)
{
    synth.Reset();
    synth.ShortMessage(Message(0xc0 | channel, program));
    synth.ShortMessage(Message(0x90 | channel, key, 127));
    return Render(synth, frames);
}

void TestSynth()
{
    Sound::Synth synth;
    assert(Sound::LoadMidiBank({}));
    const PCM fallback = Note(synth, 60);
    assert(Audible(fallback));

    const Bytes fixture = Fixture();
    assert(Sound::LoadMidiBank(fixture));
    const PCM sample = Note(synth, 60, 0, 0, 16);
    // At the root note 22.05 kHz data advances half a frame on the 44.1 kHz
    // mixer. The loop wraps from frame 5 to frame 2, including interpolation.
    const int expected[] = {0, 2000, 4000, 6000, 8000, 2000, -4000, 6000,
                            16000, 2000, -12000, -2000, 8000, 2000, -4000, 6000};
    const int gain = 6000 * 100 / 127;
    for (unsigned i = 0; i < 16; ++i)
    {
        const short scaled = short(expected[i] * gain / 32768);
        assert(sample[i * 2] == scaled && sample[i * 2 + 1] == scaled);
    }
    const PCM octave = Note(synth, 72, 0, 0, 8);
    for (unsigned i = 0; i < 8; ++i) assert(octave[i * 2] == sample[i * 4]);
    const PCM normal = Note(synth, 60, 0, 0, 64);
    synth.Reset();
    synth.ShortMessage(Message(0xe0, 127, 127));
    synth.ShortMessage(Message(0x90, 60, 127));
    const PCM bent = Render(synth, 64);
    assert(Audible(bent) && normal != bent);
    synth.ShortMessage(Message(0xe0, 0, 64));
    assert(Audible(Render(synth, 64)));

    // Voice identity and cursor are numeric state. Loading the same bytes
    // again and copying the Synth state must preserve the playback.
    Note(synth, 60, 0, 0, 33);
    Sound::Synth resumed = synth;
    assert(Sound::LoadMidiBank(fixture));
    assert(Render(synth, 256) == Render(resumed, 256));

    // Pedal holds a released note until the pedal lifts.
    synth.ShortMessage(Message(0xb0, 64, 127));
    synth.ShortMessage(Message(0x80, 60, 0));
    assert(Audible(Render(synth, Sound::OutputRate)) && synth.Sounding());
    synth.ShortMessage(Message(0xb0, 64, 0));
    assert(Audible(Render(synth, 1000)));
    Render(synth, Sound::OutputRate);
    assert(!synth.Sounding());

    // Channel volume, expression, mute, master volume and pan still affect
    // the sample voices, with no alteration of their playback position.
    Note(synth, 60);
    synth.ShortMessage(Message(0xb0, 10, 127));
    const PCM panned = Render(synth, 128);
    bool right_audible = false;
    for (unsigned i = 0; i < panned.size(); i += 2)
    {
        assert(panned[i] == 0);
        right_audible |= panned[i + 1] != 0;
    }
    assert(right_audible);
    synth.ShortMessage(Message(0xb0, 11, 0));
    assert(!Audible(Render(synth, 32)) && synth.Sounding());
    synth.ShortMessage(Message(0xb0, 11, 127));
    const unsigned char mute[] = {0xf0, 0x7f, 0x7f, 4, 1, 0, 0, 0xf7};
    synth.LongMessage(mute, sizeof mute);
    assert(!Audible(Render(synth, 32)) && synth.Sounding());
    synth.ShortMessage(Message(0xb0, 120, 0));
    assert(!synth.Sounding());

    // Bank select takes effect at the next Program Change. CC0 and CC32
    // retain each other's bits, even when the chosen bank has no region.
    synth.Reset();
    synth.ShortMessage(Message(0xb0, 0, 8));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == normal);
    synth.ShortMessage(Message(0xc0, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    const PCM variation = Render(synth, 64);
    assert(Audible(variation) && variation != normal);
    synth.ShortMessage(Message(0xb0, 32, 1));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == variation);
    synth.ShortMessage(Message(0xc0, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == normal); // bank 8/1 falls back to bank 0
    synth.ShortMessage(Message(0xb0, 32, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == normal);
    synth.ShortMessage(Message(0xc0, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == variation); // retained MSB 8
    synth.ShortMessage(Message(0xb0, 0, 0));
    synth.ShortMessage(Message(0xc0, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 64) == normal);

    // Percussion is a one-shot at the region's root note. A new key of the
    // same exclusive group cancels an in-progress hit.
    const PCM hit = Note(synth, 36, 0, 9, 8);
    assert(hit[0] == 20000 * gain / 32768 && hit[8] == 0 && !synth.Sounding());
    Note(synth, 36, 0, 9, 1);
    synth.ShortMessage(Message(0x99, 37, 127));
    const PCM choked = Render(synth, 8);
    assert(choked == Note(synth, 37, 0, 9, 8));

    // Invalid/unavailable banks stop stale DLS voices safely. New notes still
    // have precisely the original oscillator fallback.
    Note(synth, 60);
    assert(!Sound::LoadMidiBank({1, 2, 3, 4}));
    assert(!synth.Sounding() && !Audible(Render(synth, 32)));
    assert(Note(synth, 60) == fallback);
    synth.Reset();
    synth.ShortMessage(Message(0xb0, 0, 8));
    synth.ShortMessage(Message(0xb0, 32, 1));
    synth.ShortMessage(Message(0xc0, 0));
    synth.ShortMessage(Message(0x90, 60, 127));
    assert(Render(synth, 256) == fallback);
    assert(Sound::LoadMidiBank(fixture));
    Note(synth, 60);
    assert(Sound::LoadMidiBank({}));
    assert(!synth.Sounding() && !Audible(Render(synth, 32)));
    assert(Note(synth, 60) == fallback);
}

void TestInstalledBank(const char *path)
{
    Sound::Synth synth;
    const PCM oscillator = Note(synth, 60, 0, 0, 4096);
    std::ifstream file(path, std::ios::binary);
    assert(file);
    Bytes bytes((std::istreambuf_iterator<char>(file)), {});
    assert(Sound::LoadMidiBank(std::move(bytes)));
    const PCM piano = Note(synth, 60, 0, 0, 4096);
    const PCM violin = Note(synth, 60, 40, 0, 4096);
    const PCM drum = Note(synth, 36, 0, 9, 4096);
    assert(Audible(piano) && Audible(violin) && Audible(drum));
    assert(piano != oscillator && piano != violin && piano != drum);
    unsigned melodic = 0, percussion = 0;
    for (unsigned program = 0; program < 128; ++program)
    {
        assert(Audible(Note(synth, 60, program, 0, Sound::OutputRate)));
        ++melodic;
    }
    for (unsigned key = 35; key <= 81; ++key)
    {
        assert(Audible(Note(synth, key, 0, 9, Sound::OutputRate)));
        ++percussion;
    }
    assert(Sound::LoadMidiBank({}));
    assert(Note(synth, 60, 0, 0, 4096) == oscillator);
    std::printf("Installed DLS: %u melodic programs and %u standard drums rendered audible single notes.\n",
                melodic, percussion);
}
} // namespace

int main(int argc, char **argv)
{
    TestSynth();
    std::printf("Synthetic DLS playback, interpolation, controls and fallback passed (Synth size %zu).\n",
                sizeof(Sound::Synth));
    if (argc > 1) TestInstalledBank(argv[1]);
}
