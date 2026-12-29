// SPDX-License-Identifier: GPL-2.0-or-later
#include "../runtime/VolumeKeys.h"
#include <cassert>
#include <cstdio>

int main() {
    // Render test samples in memory only. Never open an audio device.
    static Sound::Mixer mixer;
    const auto source = mixer.OpenGenerator([](void *, short *out, unsigned frames) {
        std::fill_n(out, frames * 2, short(12000));
    }, nullptr);
    assert(source);
    VolumeKeys keys;
    const auto percent = [] { return VolumeKeys::percent(mixer.MasterVolume()); };
    short samples[2]{};
    assert(percent() == 100 && !mixer.MasterMute());
    assert(!keys.press(mixer, 0xaf) && !keys.press(mixer, 0x5b));
    mixer.Render(samples, 1);
    assert(samples[0] == 12000 && samples[1] == 12000);
    assert(keys.press(mixer, 0xae) && percent() == 95);
    mixer.Render(samples, 1);
    assert(samples[0] >= 11399 && samples[0] <= 11400 && samples[1] == samples[0]);
    assert(keys.press(mixer, 0xad) && mixer.MasterMute());
    assert(keys.press(mixer, 0xae) && percent() == 90 && mixer.MasterMute());
    mixer.Render(samples, 1);
    assert(!samples[0] && !samples[1]);
    assert(keys.press(mixer, 0xad) && !mixer.MasterMute());
    mixer.Render(samples, 1);
    assert(samples[0] >= 10799 && samples[0] <= 10800);
    // Simulate a balance adjustment in Windows, then run down to silence
    // and back up. The left channel must remain at half the right level.
    mixer.SetMasterVolume(0xffff8000u);
    for (int i = 95; i >= 0; i -= 5) assert(keys.press(mixer, 0xae) && percent() == i);
    assert(!keys.press(mixer, 0xae));
    for (int i = 5; i <= 100; i += 5) assert(keys.press(mixer, 0xaf) && percent() == i);
    assert(mixer.MasterVolume() == 0xffff8000u);
    mixer.Render(samples, 1);
    assert(samples[0] == 6000 && samples[1] == 12000);
    mixer.Close(source);
    puts("Win98 master volume, mute, stereo balance and rendered PCM passed");
}
