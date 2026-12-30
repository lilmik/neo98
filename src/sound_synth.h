// SPDX-License-Identifier: GPL-2.0-or-later
// The General MIDI software synthesizer of NEO98. It is the lower half of the
// MIDI output device in src/x86_midi_out.cpp, the way the mixer is the lower
// half of the wave output device: WINMM checks arguments, this file makes the
// sound, and the mixer carries it to the speaker.
// Windows 98 without a MIDI driver counts zero MIDI devices and every program
// with music stays silent. A Windows 98 with a sound card but without a synth
// on it reports an external MIDI port and is silent too, because the notes go
// out of a cable. This port plays music through its software synthesizer.
// When the host supplies a DLS1 bank from the installed Windows tree, voices
// play its PCM instrument regions. Otherwise they use the oscillator bank
// selected by General MIDI program family.
#pragma once
#include <cstdint>
#include <vector>

namespace Sound
{
// How many notes sound at once. A voice that is needed while all of them are
// busy takes the oldest one, which is what a card of 1998 did.
constexpr unsigned SynthVoices = 32;
constexpr unsigned MidiChannels = 16;

// Installs a read-only bank for all MIDI devices. The host calls this before
// audio starts, or after it stops. An empty vector releases the bank.
bool LoadMidiBank(std::vector<uint8_t> bytes);

class Synth
{
  public:
    // A channel message in the packing of midiOutShortMsg: status in the low
    // byte, the two data bytes above it. A running status is not allowed here,
    // because midiOutShortMsg never carries one.
    void ShortMessage(unsigned message);
    // A system exclusive block. Only the two messages that change the sound
    // are followed: the General MIDI reset and the master volume of the
    // universal real time block.
    void LongMessage(const unsigned char *bytes, unsigned length);
    // Silences everything and puts every channel back to its power-on state.
    void Reset();
    void AllNotesOff();
    // Writes `frames` stereo frames. This runs on the host audio thread.
    void Render(short *out, unsigned frames);
    // Whether any voice is still sounding. midiOutReset and the MCI sequencer
    // ask, because a file is over when the last note has died away.
    bool Sounding() const;

  private:
    struct Voice
    {
        bool used = false, held = false;
        unsigned channel = 0, key = 0, velocity = 0;
        unsigned wave = 0;          // 0 square, 1 triangle, 2 noise, 3+ DLS region ID
        unsigned phase = 0, step = 0;
        unsigned noise = 0x1234abcdu; // DLS uses this for the fractional PCM position
        unsigned envelope = 0;      // 0 attack, 1 decay, 2 sustain, 3 release
        unsigned level = 0;         // 0 to 0x10000
        unsigned age = 0;
        unsigned attack = 0, decay = 0, sustain = 0, release = 0;
        unsigned bank_stamp = 0;
        unsigned pitch_level = 0, pitch_envelope = 0;
        unsigned pitch_attack = 0, pitch_decay = 0, pitch_sustain = 0, pitch_release = 0;
    };
    struct Channel
    {
        unsigned program = 0;
        unsigned volume = 100, expression = 127, pan = 64;
        unsigned bend = 8192;
        unsigned bend_range = 2;    // semitones, the General MIDI default
        bool sustain = false;
        unsigned bank = 0;         // active bank of the current program
        unsigned bank_select = 0;  // CC0/32, latched by Program Change
    };
    Voice voices[SynthVoices];
    Channel channels[MidiChannels];
    unsigned master = 0x4000;       // 0 to 0x4000, the universal master volume
    unsigned clock = 0;

    void NoteOn(unsigned channel, unsigned key, unsigned velocity);
    void NoteOff(unsigned channel, unsigned key);
    void Controller(unsigned channel, unsigned number, unsigned value);
    void ReleaseHeld(unsigned channel);
    unsigned StepOf(const Channel &channel, unsigned key) const;
    void Retune(unsigned channel);
};
} // namespace Sound
