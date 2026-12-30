// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// Read-only DLS Level 1 instrument bank. All parsing and allocation happen at
// Load; the mixer can retain a region pointer until the bank is reloaded.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace Sound
{
struct DlsRegion
{
    const uint8_t *pcm = nullptr; // little-endian signed 16-bit interleaved PCM
    unsigned frames = 0, sample_rate = 0, channels = 0;
    unsigned root_note = 60, loop_start = 0, loop_length = 0;
    int fine_tune = 0; // cents relative to root_note
    unsigned gain_q16 = 65536;
    unsigned attack_ms = 0, decay_ms = 0, sustain_q16 = 65536, release_ms = 0;
    int pan = 0; // -500 (left) to +500 (right)
    unsigned pitch_attack_ms = 0, pitch_decay_ms = 0;
    unsigned pitch_sustain_q16 = 65536, pitch_release_ms = 0;
    int pitch_depth_cents = 0;
    int attack_velocity_timecents = 0, decay_key_timecents = 0;
    int pitch_attack_velocity_timecents = 0, pitch_decay_key_timecents = 0;
    unsigned key_low = 0, key_high = 127, velocity_low = 0, velocity_high = 127;
    unsigned key_group = 0, id = 0, instrument_id = 0;

    int Sample(unsigned frame, unsigned channel = 0) const
    {
        if (!pcm || frame >= frames || channel >= channels) return 0;
        const auto *at = pcm + (size_t(frame) * channels + channel) * 2;
        const unsigned value = unsigned(at[0]) | unsigned(at[1]) << 8;
        return int(value) - (value >= 0x8000u ? 0x10000 : 0);
    }
};

class DlsBank
{
  public:
    DlsBank() = default;
    DlsBank(const DlsBank &) = delete;
    DlsBank &operator=(const DlsBank &) = delete;
    DlsBank(DlsBank &&) = delete;
    DlsBank &operator=(DlsBank &&) = delete;

    bool Load(std::vector<uint8_t> bytes)
    {
        Clear();
        if (bytes.size() > MaxBankBytes || bytes.size() < 12) return false;
        storage = std::move(bytes);
        if (Parse()) return true;
        Clear();
        return false;
    }

    bool Ready() const { return !instruments.empty(); }
    void Clear()
    {
        std::vector<const DlsRegion *>().swap(region_index);
        std::vector<Instrument>().swap(instruments);
        std::vector<uint8_t>().swap(storage);
    }

    // The one-based ID is deterministic when the same bank is reloaded.
    const DlsRegion *ById(unsigned id) const
    {
        return id && id <= region_index.size() ? region_index[id - 1] : nullptr;
    }

    // DLS stores the MIDI bank MSB and LSB in separate bytes. The public
    // bank argument uses the usual packed 14-bit MIDI value.
    const DlsRegion *Select(unsigned program, unsigned key, unsigned velocity,
                            bool percussion = false, unsigned bank = 0) const
    {
        if (program > 127 || key > 127 || velocity > 127 || bank > 0x3fff) return nullptr;
        const unsigned bank_id = ((bank & 0x3f80u) << 1) | (bank & 127u) |
                                 (percussion ? 0x80000000u : 0u);
        if (const auto *region = FindRegion(bank_id, program, key, velocity)) return region;
        const unsigned default_bank = percussion ? 0x80000000u : 0u;
        if (bank_id != default_bank)
            if (const auto *region = FindRegion(default_bank, program, key, velocity)) return region;
        if (percussion && program != 0) return FindRegion(default_bank, 0, key, velocity);
        return nullptr;
    }

  private:
    // Bound initialization resources, even for a corrupt bank. GM.DLS is
    // approximately 3.5 MB with fewer than 2,000 regions and 500 waves.
    static constexpr size_t MaxBankBytes = 64u * 1024u * 1024u;
    static constexpr unsigned MaxWaves = 65535u, MaxRegions = 65535u, MaxInstruments = 4096u;

    struct Bytes
    {
        const uint8_t *data = nullptr;
        size_t size = 0;
        explicit operator bool() const { return data != nullptr; }
        unsigned U16(size_t at) const
        {
            return unsigned(data[at]) | unsigned(data[at + 1]) << 8;
        }
        uint32_t U32(size_t at) const { return uint32_t(U16(at)) | uint32_t(U16(at + 2)) << 16; }
        int S16(size_t at) const
        {
            const unsigned value = U16(at);
            return int(value) - (value >= 0x8000u ? 0x10000 : 0);
        }
        int32_t S32(size_t at) const
        {
            const uint32_t value = U32(at);
            return value <= 0x7fffffffu ? int32_t(value) : -1 - int32_t(~value);
        }
        Bytes Tail(size_t at) const { return {data + at, size - at}; }
    };

    static constexpr uint32_t Id(char a, char b, char c, char d)
    {
        return uint32_t(a) | uint32_t(b) << 8 | uint32_t(c) << 16 | uint32_t(d) << 24;
    }

    struct Chunk
    {
        uint32_t id = 0, type = 0;
        Bytes bytes;
        size_t offset = 0;
        bool IsList(uint32_t name) const { return id == Id('L', 'I', 'S', 'T') && type == name; }
    };

    struct Chunks
    {
        Bytes bytes;
        size_t at = 0;
        bool valid = true;

        bool Next(Chunk &chunk)
        {
            if (!valid || at == bytes.size) return false;
            if (bytes.size - at < 8) return valid = false;
            const size_t size = bytes.U32(at + 4);
            if (size > bytes.size - at - 8 || (size & 1u) > bytes.size - at - 8 - size)
                return valid = false;
            chunk = {bytes.U32(at), 0, {bytes.data + at + 8, size}, at};
            if (chunk.id == Id('L', 'I', 'S', 'T') || chunk.id == Id('R', 'I', 'F', 'F'))
            {
                if (size < 4) return valid = false;
                chunk.type = chunk.bytes.U32(0);
                chunk.bytes = chunk.bytes.Tail(4);
            }
            at += 8 + size + (size & 1u);
            return true;
        }
    };

    struct Wave
    {
        size_t offset = 0;
        DlsRegion region;
        int32_t attenuation = 0;
    };
    struct Art
    {
        // DLS timecents are signed 16.16. INT32_MIN represents instantaneous.
        int32_t attack = INT32_MIN, decay = INT32_MIN, release = INT32_MIN;
        int32_t sustain = 1000 * 65536;
        int32_t pitch_attack = INT32_MIN, pitch_decay = INT32_MIN, pitch_release = INT32_MIN;
        int32_t pitch_sustain = 1000 * 65536, pitch_depth = 0;
        int32_t pan = 0, gain = 0, pitch = 0;
        int32_t attack_velocity = 0, decay_key = 0;
        int32_t pitch_attack_velocity = 0, pitch_decay_key = 0;
    };
    struct Instrument
    {
        unsigned bank = 0, program = 0;
        std::vector<DlsRegion> regions;
    };

    std::vector<uint8_t> storage;
    std::vector<Instrument> instruments;
    std::vector<const DlsRegion *> region_index;

    static bool SetOnce(Bytes &field, Bytes value)
    {
        if (field) return false;
        field = value;
        return true;
    }

    static bool ReadSample(Bytes sample, DlsRegion &region, int32_t &attenuation)
    {
        if (!sample || sample.size < 20) return false;
        const size_t header = sample.U32(0);
        if (header < 20 || header > sample.size) return false;
        const unsigned root = sample.U16(4), count = sample.U32(16);
        if (root > 127 || count > 1) return false;
        region.root_note = root;
        region.fine_tune = sample.S16(6);
        attenuation = sample.S32(8);
        region.loop_start = region.loop_length = 0;
        if (!count) return true;
        const Bytes loop = sample.Tail(header);
        if (loop.size < 16 || loop.U32(0) < 16 || loop.U32(0) > loop.size ||
            loop.U32(4) != 0) return false; // forward loop in DLS1
        const unsigned start = loop.U32(8), length = loop.U32(12);
        if (!length || start >= region.frames || length > region.frames - start) return false;
        region.loop_start = start;
        region.loop_length = length;
        return true;
    }

    static bool ReadWave(const Chunk &list, Wave &wave)
    {
        Bytes format, sample, pcm;
        Chunks chunks{list.bytes};
        Chunk chunk;
        while (chunks.Next(chunk))
        {
            if (chunk.id == Id('f', 'm', 't', ' ') && !SetOnce(format, chunk.bytes)) return false;
            if (chunk.id == Id('w', 's', 'm', 'p') && !SetOnce(sample, chunk.bytes)) return false;
            if (chunk.id == Id('d', 'a', 't', 'a') && !SetOnce(pcm, chunk.bytes)) return false;
        }
        if (!chunks.valid || !format || format.size < 16 || !pcm || !pcm.size) return false;
        const unsigned channels = format.U16(2), rate = format.U32(4);
        const unsigned align = format.U16(12);
        // DLS1 GM.DLS supplies uncompressed signed 16-bit PCM. A stereo
        // WAVEFORMATEX is also accepted. Other wave formats are unsupported.
        if (format.U16(0) != 1 || !channels || channels > 2 ||
            rate < 1000 || rate > 384000 || format.U16(14) != 16 ||
            align != channels * 2 || format.U32(8) != rate * align ||
            pcm.size % align != 0) return false;
        wave.offset = list.offset;
        wave.region.pcm = pcm.data;
        wave.region.frames = unsigned(pcm.size / align);
        wave.region.sample_rate = rate;
        wave.region.channels = channels;
        return !sample || ReadSample(sample, wave.region, wave.attenuation);
    }

    static bool ReadArt(Bytes list, Art &art)
    {
        Chunks chunks{list};
        Chunk chunk;
        while (chunks.Next(chunk))
        {
            if (chunk.id != Id('a', 'r', 't', '1')) continue;
            const Bytes data = chunk.bytes;
            if (data.size < 8) return false;
            const size_t header = data.U32(0), count = data.U32(4);
            if (header < 8 || header > data.size || count > (data.size - header) / 12)
                return false;
            for (size_t i = 0; i < count; ++i)
            {
                const size_t at = header + i * 12;
                const unsigned source = data.U16(at), control = data.U16(at + 2);
                const unsigned destination = data.U16(at + 4), transform = data.U16(at + 6);
                const int32_t scale = data.S32(at + 8);
                if (control || transform) continue;
                if (!source)
                {
                    switch (destination)
                    {
                    case 0x0001: art.gain = scale; break;
                    case 0x0003: art.pitch = scale; break;
                    case 0x0004: art.pan = scale; break;
                    case 0x0206: art.attack = scale; break;
                    case 0x0207: art.decay = scale; break;
                    case 0x0209: art.release = scale; break;
                    case 0x020a: art.sustain = scale; break;
                    case 0x030a: art.pitch_attack = scale; break;
                    case 0x030b: art.pitch_decay = scale; break;
                    case 0x030d: art.pitch_release = scale; break;
                    case 0x030e: art.pitch_sustain = scale; break;
                    }
                }
                else if (source == 5 && destination == 0x0003) art.pitch_depth = scale;
                else if (source == 2 && destination == 0x0206) art.attack_velocity = scale;
                else if (source == 3 && destination == 0x0207) art.decay_key = scale;
                else if (source == 2 && destination == 0x030a) art.pitch_attack_velocity = scale;
                else if (source == 3 && destination == 0x030b) art.pitch_decay_key = scale;
            }
        }
        return chunks.valid;
    }

    static unsigned Milliseconds(int32_t value)
    {
        if (value == INT32_MIN) return 0;
        const double ms = 1000.0 * std::exp2(double(value) / (65536.0 * 1200.0));
        return unsigned(std::min(ms + 0.5, 120000.0));
    }

    static unsigned Sustain(int32_t value)
    {
        return unsigned(std::clamp(value, int32_t(0), int32_t(1000 * 65536))) / 1000;
    }

    static void ApplyArt(const Art &art, int32_t attenuation, DlsRegion &region)
    {
        // DLS gain uses signed centibels (0.1 dB) in 16.16 units.
        const double gain = std::pow(10.0, (double(attenuation) + art.gain) / (200.0 * 65536.0));
        region.gain_q16 = unsigned(std::min(gain * 65536.0 + 0.5, 524288.0));
        region.fine_tune += art.pitch / 65536;
        region.pan = std::clamp(art.pan / 65536, -500, 500);
        region.attack_ms = Milliseconds(art.attack);
        region.decay_ms = Milliseconds(art.decay);
        region.release_ms = Milliseconds(art.release);
        region.sustain_q16 = Sustain(art.sustain);
        region.pitch_attack_ms = Milliseconds(art.pitch_attack);
        region.pitch_decay_ms = Milliseconds(art.pitch_decay);
        region.pitch_release_ms = Milliseconds(art.pitch_release);
        region.pitch_sustain_q16 = Sustain(art.pitch_sustain);
        region.pitch_depth_cents = art.pitch_depth / 65536;
        region.attack_velocity_timecents = art.attack_velocity / 65536;
        region.decay_key_timecents = art.decay_key / 65536;
        region.pitch_attack_velocity_timecents = art.pitch_attack_velocity / 65536;
        region.pitch_decay_key_timecents = art.pitch_decay_key / 65536;
    }

    static bool ReadRegion(Bytes list, const std::vector<const Wave *> &cues,
                           const Art &instrument_art, DlsRegion &region)
    {
        Chunks chunks{list};
        Chunk chunk;
        Bytes header, link, sample;
        Art art = instrument_art;
        while (chunks.Next(chunk))
        {
            if (chunk.id == Id('r', 'g', 'n', 'h') && !SetOnce(header, chunk.bytes)) return false;
            if (chunk.id == Id('w', 'l', 'n', 'k') && !SetOnce(link, chunk.bytes)) return false;
            if (chunk.id == Id('w', 's', 'm', 'p') && !SetOnce(sample, chunk.bytes)) return false;
            if (chunk.IsList(Id('l', 'a', 'r', 't')) && !ReadArt(chunk.bytes, art)) return false;
        }
        if (!chunks.valid || !header || header.size < 12 || !link || link.size < 12)
            return false;
        const unsigned index = link.U32(8);
        if (index >= cues.size()) return false;
        region = cues[index]->region;
        region.key_low = header.U16(0);
        region.key_high = header.U16(2);
        region.velocity_low = header.U16(4);
        region.velocity_high = header.U16(6);
        region.key_group = header.U16(10);
        if (region.key_low > region.key_high || region.key_high > 127 ||
            region.velocity_low > region.velocity_high || region.velocity_high > 127) return false;
        int32_t attenuation = cues[index]->attenuation;
        if (sample && !ReadSample(sample, region, attenuation)) return false;
        ApplyArt(art, attenuation, region);
        return true;
    }

    static bool ReadInstrument(Bytes list, const std::vector<const Wave *> &cues,
                               Instrument &instrument, unsigned &total_regions)
    {
        Bytes header, regions;
        Art art;
        Chunks chunks{list};
        Chunk chunk;
        while (chunks.Next(chunk))
        {
            if (chunk.id == Id('i', 'n', 's', 'h') && !SetOnce(header, chunk.bytes)) return false;
            if (chunk.IsList(Id('l', 'r', 'g', 'n')) && !SetOnce(regions, chunk.bytes)) return false;
            if (chunk.IsList(Id('l', 'a', 'r', 't')) && !ReadArt(chunk.bytes, art)) return false;
        }
        if (!chunks.valid || !header || header.size < 12 || !regions) return false;
        const unsigned count = header.U32(0);
        instrument.bank = header.U32(4);
        instrument.program = header.U32(8);
        if (!count || count > MaxRegions - total_regions || instrument.program > 127 ||
            (instrument.bank & ~0x80007f7fu)) return false;
        instrument.regions.reserve(count);
        Chunks region_chunks{regions};
        while (region_chunks.Next(chunk))
        {
            if (!chunk.IsList(Id('r', 'g', 'n', ' '))) continue;
            if (instrument.regions.size() >= count) return false;
            DlsRegion region;
            if (!ReadRegion(chunk.bytes, cues, art, region)) return false;
            instrument.regions.push_back(region);
        }
        total_regions += count;
        return region_chunks.valid && instrument.regions.size() == count;
    }

    static auto Key(const Instrument &instrument)
    {
        return std::make_pair(instrument.bank, instrument.program);
    }

    bool Parse()
    {
        Chunks file{{storage.data(), storage.size()}};
        Chunk chunk;
        if (!file.Next(chunk) || chunk.id != Id('R', 'I', 'F', 'F') ||
            chunk.type != Id('D', 'L', 'S', ' ')) return false;
        Chunks root{chunk.bytes};
        Bytes pool, table, list, collection_header;
        while (root.Next(chunk))
        {
            if (chunk.IsList(Id('w', 'v', 'p', 'l')) && !SetOnce(pool, chunk.bytes)) return false;
            if (chunk.id == Id('p', 't', 'b', 'l') && !SetOnce(table, chunk.bytes)) return false;
            if (chunk.IsList(Id('l', 'i', 'n', 's')) && !SetOnce(list, chunk.bytes)) return false;
            if (chunk.id == Id('c', 'o', 'l', 'h') && !SetOnce(collection_header, chunk.bytes)) return false;
        }
        if (!root.valid || !pool || !table || table.size < 8 || !list ||
            !collection_header || collection_header.size < 4) return false;
        const size_t table_header = table.U32(0), wave_count = table.U32(4);
        if (table_header < 8 || table_header > table.size || !wave_count ||
            wave_count > MaxWaves || wave_count > (table.size - table_header) / 4) return false;

        std::vector<Wave> waves;
        Chunks wave_chunks{pool};
        while (wave_chunks.Next(chunk))
        {
            if (!chunk.IsList(Id('w', 'a', 'v', 'e'))) continue;
            if (waves.size() >= MaxWaves) return false;
            Wave wave;
            if (!ReadWave(chunk, wave)) return false;
            waves.push_back(wave);
        }
        if (!wave_chunks.valid) return false;
        std::vector<const Wave *> cues;
        cues.reserve(wave_count);
        for (size_t i = 0; i < wave_count; ++i)
        {
            const size_t offset = table.U32(table_header + i * 4);
            const auto wave = std::lower_bound(waves.begin(), waves.end(), offset,
                [](const Wave &candidate, size_t at) { return candidate.offset < at; });
            if (wave == waves.end() || wave->offset != offset) return false;
            cues.push_back(&*wave);
        }

        const unsigned instrument_count = collection_header.U32(0);
        if (!instrument_count || instrument_count > MaxInstruments) return false;
        instruments.reserve(instrument_count);
        Chunks instrument_chunks{list};
        unsigned total_regions = 0;
        while (instrument_chunks.Next(chunk))
        {
            if (!chunk.IsList(Id('i', 'n', 's', ' '))) continue;
            if (instruments.size() >= instrument_count) return false;
            Instrument instrument;
            if (!ReadInstrument(chunk.bytes, cues, instrument, total_regions)) return false;
            instruments.push_back(std::move(instrument));
        }
        if (!instrument_chunks.valid || instruments.size() != instrument_count) return false;
        std::sort(instruments.begin(), instruments.end(),
            [](const Instrument &a, const Instrument &b) { return Key(a) < Key(b); });
        for (size_t i = 1; i < instruments.size(); ++i)
            if (Key(instruments[i - 1]) == Key(instruments[i])) return false;
        region_index.reserve(total_regions);
        for (unsigned i = 0; i < instruments.size(); ++i)
            for (auto &region : instruments[i].regions)
            {
                region.id = unsigned(region_index.size()) + 1;
                region.instrument_id = i;
                region_index.push_back(&region);
            }
        return true;
    }

    const DlsRegion *FindRegion(unsigned bank, unsigned program, unsigned key, unsigned velocity) const
    {
        const auto id = std::make_pair(bank, program);
        const auto instrument = std::lower_bound(instruments.begin(), instruments.end(), id,
            [](const Instrument &candidate, const auto &target) { return Key(candidate) < target; });
        if (instrument == instruments.end() || Key(*instrument) != id) return nullptr;
        for (const auto &region : instrument->regions)
            if (key >= region.key_low && key <= region.key_high &&
                velocity >= region.velocity_low && velocity <= region.velocity_high)
                return &region;
        return nullptr;
    }
};

} // namespace Sound
