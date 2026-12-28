// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Host tests for the metronome core. Test 10 treats the earlier implementation (test/legacy/, compiled
// with its symbols renamed to legacy_*) as the golden reference: start() must match it sample for sample.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <random>
#include <string>
#include <vector>

#include "metronome_core.h"

// Symbols of the earlier implementation (renamed with -D at compile time)
extern "C" {
struct LegacyCore;
LegacyCore* legacy_create(int sample_rate);
void legacy_destroy(LegacyCore* core);
void legacy_set_sound(LegacyCore* core, int sound, const float* pcm, int count);
void legacy_start(LegacyCore* core, double bpm, int beats_per_measure, int beat_unit,
                  int accent_first_beat, const double* subdivision, int subdivision_count);
int legacy_next_beat_frames(const LegacyCore* core);
int legacy_render(LegacyCore* core, float* out, int count, int* beat_offsets, int* beat_indices, int max_events);
}

static int failures = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            ++failures;                                   \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
        }                                                 \
    } while (0)

// Reference beat lengths: a floating-point accumulator floored on every beat. The core must match it beat by beat.
static std::vector<long> OldBeatStarts(double bpm, int unit, int beats) {
    std::vector<long> starts;
    double acc = 0;
    long pos = 0;
    for (int i = 0; i < beats; ++i) {
        starts.push_back(pos);
        acc += 44100.0 * 60.0 / bpm * 4.0 / unit;
        const long f = std::max(1L, (long)std::floor(acc));
        acc -= f;
        pos += f;
    }
    return starts;
}

static MetronomeCore* MakeCore(int click_len, int accent_len, int sub_len) {
    MetronomeCore* c = metronome_core_create(44100);
    std::vector<float> click(click_len, 0.25f), accent(accent_len, 0.5f), sub(sub_len, 0.125f);
    metronome_core_set_sound(c, METRONOME_SOUND_CLICK, click.data(), click_len);
    metronome_core_set_sound(c, METRONOME_SOUND_ACCENT, accent.data(), accent_len);
    if (sub_len > 0) metronome_core_set_sound(c, METRONOME_SOUND_SUB, sub.data(), sub_len);
    return c;
}

// Test sound that varies over time (not a constant, so an offset would show up)
static std::vector<float> Tone(int len, float amp, int period) {
    std::vector<float> v(len);
    for (int i = 0; i < len; ++i) v[i] = amp * std::sin(2 * 3.14159265f * i / period) * (1.0f - (float)i / len);
    return v;
}

int main() {
    // 1. Beat positions match the reference beat by beat (many tempos and meters, about 10 minutes each, no drift); block size does not matter
    for (double bpm : {30.0, 61.0, 120.0, 137.0, 300.0}) {
        for (int unit : {2, 4, 8}) {
            MetronomeCore* c = MakeCore(100, 100, 0);
            metronome_core_start(c, bpm, 7, unit, 1, nullptr, 0);
            const int beats = (int)(bpm * 10);
            auto want = OldBeatStarts(bpm, unit, beats);
            std::vector<float> buf(512);
            int off[8], idx[8];
            long pos = 0;
            int got = 0;
            bool ok = true;
            while (got < beats) {
                const int n = metronome_core_render(c, buf.data(), 512, off, idx, 8);
                for (int e = 0; e < n && got < beats; ++e, ++got) {
                    if (pos + off[e] != want[got] || idx[e] != got % 7) { ok = false; break; }
                }
                if (!ok) break;
                pos += 512;
            }
            CHECK(ok, "beat grid mismatch bpm=%.0f unit=%d at beat %d", bpm, unit, got);
            metronome_core_destroy(c);
        }
    }

    // 2. Rendering per beat: next_beat_frames is exactly the length of each beat, and each render starts with exactly one beat event
    {
        MetronomeCore* c = MakeCore(100, 100, 0);
        metronome_core_start(c, 137, 4, 4, 1, nullptr, 0);
        auto want = OldBeatStarts(137, 4, 200);
        bool ok = true;
        for (int b = 0; b < 199; ++b) {
            const int frames = metronome_core_next_beat_frames(c);
            if (frames != want[b + 1] - want[b]) { ok = false; break; }
            std::vector<float> buf(frames);
            int off[4], idx[4];
            const int n = metronome_core_render(c, buf.data(), frames, off, idx, 4);
            if (n != 1 || off[0] != 0 || idx[0] != b % 4) { ok = false; break; }
        }
        CHECK(ok, "per-beat rendering mismatch");
        metronome_core_destroy(c);
    }

    // 3. Positions and levels of accent, regular beat and subdivision
    {
        MetronomeCore* c = MakeCore(10, 10, 10);
        const double subs[] = {0.5};
        metronome_core_start(c, 120, 4, 4, 1, subs, 1);  // 22050 frames per beat
        std::vector<float> buf(22050 * 2);
        metronome_core_render(c, buf.data(), (int)buf.size(), nullptr, nullptr, 0);
        CHECK(std::fabs(buf[0] - 0.5f) < 1e-6, "beat 0 accent: %f", buf[0]);
        CHECK(std::fabs(buf[11025] - 0.125f) < 1e-6, "sub at half beat: %f", buf[11025]);
        CHECK(std::fabs(buf[22050] - 0.25f) < 1e-6, "beat 1 click: %f", buf[22050]);
        CHECK(buf[20] == 0.0f && buf[11040] == 0.0f, "silence between sounds");
        metronome_core_destroy(c);
    }

    // 4. Accent off: beat 0 is a regular beat too
    {
        MetronomeCore* c = MakeCore(10, 10, 0);
        metronome_core_start(c, 120, 4, 4, 0, nullptr, 0);
        float v[4];
        metronome_core_render(c, v, 4, nullptr, nullptr, 0);
        CHECK(std::fabs(v[0] - 0.25f) < 1e-6, "no accent: %f", v[0]);
        metronome_core_destroy(c);
    }

    // 5. An empty subdivision sound falls back to the regular beat
    {
        MetronomeCore* c = MakeCore(10, 10, 0);
        const double subs[] = {0.5};
        metronome_core_start(c, 120, 4, 4, 1, subs, 1);
        std::vector<float> buf(22050);
        metronome_core_render(c, buf.data(), 22050, nullptr, nullptr, 0);
        CHECK(std::fabs(buf[11025] - 0.25f) < 1e-6, "sub falls back to click: %f", buf[11025]);
        metronome_core_destroy(c);
    }

    // 6. Tails overlap the next beat instead of being cut: 8820 frames per beat at 300 BPM, 10000-frame sound
    {
        MetronomeCore* c = MakeCore(10000, 10000, 0);
        metronome_core_start(c, 300, 4, 4, 0, nullptr, 0);
        std::vector<float> buf(8820 * 2);
        metronome_core_render(c, buf.data(), (int)buf.size(), nullptr, nullptr, 0);
        CHECK(std::fabs(buf[8820 + 100] - 0.5f) < 1e-6, "overlap sums: %f", buf[8920]);
        CHECK(std::fabs(buf[10000 + 100] - 0.25f) < 1e-6, "first tail ended: %f", buf[10100]);
        metronome_core_destroy(c);
    }

    // 7. Sums above 0.9 are soft-limited and never exceed 1
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> loud(20000, 0.8f);
        metronome_core_set_sound(c, METRONOME_SOUND_CLICK, loud.data(), 20000);
        metronome_core_start(c, 300, 4, 4, 0, nullptr, 0);
        std::vector<float> buf(20000);
        metronome_core_render(c, buf.data(), 20000, nullptr, nullptr, 0);
        float peak = 0;
        for (float v : buf) peak = std::max(peak, std::fabs(v));
        CHECK(peak <= 1.0f && peak > 0.9f, "soft limit peak %f", peak);
        CHECK(std::fabs(buf[0] - 0.8f) < 1e-6, "below knee untouched: %f", buf[0]);
        metronome_core_destroy(c);
    }

    // 7c. Export: correct WAV header, samples identical to rendering from the top, and playback is not disturbed
    {
        std::vector<float> tone = Tone(4000, 0.6f, 40);
        MetronomeCore* live = metronome_core_create(44100);
        MetronomeCore* ref = metronome_core_create(44100);
        const MetronomeStep steps[] = {{0, 0.0, 0, 1.0f}, {1, 0.5, 0, 0.7f}};
        for (MetronomeCore* c : {live, ref}) {
            metronome_core_set_slot(c, 0, tone.data(), 4000, 0, 0);
            metronome_core_start_pattern(c, 137, 4, 4, 2, steps, 2);
        }
        std::vector<short> played(10000);
        metronome_core_render_s16(live, played.data(), 10000, nullptr, nullptr, 0);   // now playing
        // random number in the file name, so parallel runs do not overwrite each other
        const std::filesystem::path file = std::filesystem::temp_directory_path() / ("metronome_export_test_" + std::to_string(std::random_device{}()) + ".wav");
        const std::string path = file.string();
        const int n = metronome_core_export_wav(live, 2.0, path.c_str());
        CHECK(n == 88200, "export frames %d", n);
        std::vector<unsigned char> bytes(44 + 88200 * 2);
        FILE* f = std::fopen(path.c_str(), "rb");
        CHECK(f != nullptr, "cannot open exported file %s", path.c_str());
        if (f != nullptr) {
            const size_t got = std::fread(bytes.data(), 1, bytes.size(), f);
            CHECK(got == bytes.size(), "file too short: %zu bytes", got);
            CHECK(std::fgetc(f) == EOF && std::ferror(f) == 0, "extra bytes after the WAV data");
            std::fclose(f);
        }
        CHECK(std::memcmp(bytes.data(), "RIFF", 4) == 0 && std::memcmp(bytes.data() + 8, "WAVEfmt ", 8) == 0 && std::memcmp(bytes.data() + 36, "data", 4) == 0, "wav header");
        std::vector<short> want(88200);
        metronome_core_render_s16(ref, want.data(), 88200, nullptr, nullptr, 0);
        bool same = true;
        for (int i = 0; i < 88200 && same; ++i) same = (short)(bytes[44 + 2 * i] | (bytes[45 + 2 * i] << 8)) == want[i];
        CHECK(same, "export == render from beat 0");
        std::vector<short> next(100), refNext(100);
        metronome_core_render_s16(live, next.data(), 100, nullptr, nullptr, 0);
        MetronomeCore* ref2 = metronome_core_create(44100);
        metronome_core_set_slot(ref2, 0, tone.data(), 4000, 0, 0);
        metronome_core_start_pattern(ref2, 137, 4, 4, 2, steps, 2);
        std::vector<short> skip(10000);
        metronome_core_render_s16(ref2, skip.data(), 10000, nullptr, nullptr, 0);
        metronome_core_render_s16(ref2, refNext.data(), 100, nullptr, nullptr, 0);
        CHECK(next == refNext, "live playback continues undisturbed after export");
        const std::string missing = (std::filesystem::path(path + ".missing") / "x.wav").string();  // the directory does not exist
        CHECK(metronome_core_export_wav(live, 0, path.c_str()) == -1 && metronome_core_export_wav(live, 2, missing.c_str()) == -1, "bad args fail");
        std::error_code ignored;
        std::filesystem::remove(file, ignored);
        for (MetronomeCore* c : {live, ref, ref2}) metronome_core_destroy(c);
    }

    // 8. 16-bit output matches the float output
    {
        MetronomeCore* a = MakeCore(50, 50, 0);
        MetronomeCore* b = MakeCore(50, 50, 0);
        metronome_core_start(a, 120, 4, 4, 1, nullptr, 0);
        metronome_core_start(b, 120, 4, 4, 1, nullptr, 0);
        float f[100];
        short s[100];
        metronome_core_render(a, f, 100, nullptr, nullptr, 0);
        metronome_core_render_s16(b, s, 100, nullptr, nullptr, 0);
        CHECK(s[0] == (short)std::lround(f[0] * 32767) && s[60] == 0, "s16 %d %d", s[0], s[60]);
        metronome_core_destroy(a);
        metronome_core_destroy(b);
    }

    // 9. start drops old tails and restarts from beat 0
    {
        MetronomeCore* c = MakeCore(30000, 30000, 0);
        metronome_core_start(c, 120, 4, 4, 1, nullptr, 0);
        std::vector<float> buf(1000);
        metronome_core_render(c, buf.data(), 1000, nullptr, nullptr, 0);
        metronome_core_start(c, 120, 4, 4, 1, nullptr, 0);
        int off[2], idx[2];
        metronome_core_render(c, buf.data(), 1000, off, idx, 2);
        CHECK(idx[0] == 0 && off[0] == 0 && std::fabs(buf[0] - 0.5f) < 1e-6, "restart");
        metronome_core_destroy(c);
    }

    // 10. Golden test: start() matches the earlier implementation sample for sample, and so do the beat events.
    // Covers many tempos and meters, accent on and off, all 8 subdivisions, long and short tails, and rendering in blocks and per beat.
    {
        const std::vector<std::vector<double>> subdivisions = {
            {}, {0.5}, {1.0 / 3, 2.0 / 3}, {0.25, 0.5, 0.75}, {0.5, 0.75}, {0.25, 0.5}, {0.75}, {0.25},
            {0.5, 0.5, 0.2}, {0.999, 0.001}};  // last two: duplicate and extreme positions
        const std::vector<float> accent = Tone(2600, 0.6f, 50), click = Tone(1800, 0.4f, 70), sub = Tone(900, 0.3f, 90);
        const std::vector<float> longAccent = Tone(30000, 0.5f, 40), longClick = Tone(26000, 0.45f, 55);
        int cases = 0, bad = 0;
        for (double bpm : {40.0, 97.0, 120.0, 183.0, 300.0}) {
            for (int unit : {4, 8}) {
                for (int beats : {1, 3, 4, 7}) {
                    for (int acc : {0, 1}) {
                        for (size_t si = 0; si < subdivisions.size(); ++si) {
                            for (int longSounds : {0, 1}) {
                                for (int perBeat : {0, 1}) {
                                    const auto& A = longSounds ? longAccent : accent;
                                    const auto& C = longSounds ? longClick : click;
                                    MetronomeCore* n = metronome_core_create(44100);
                                    LegacyCore* l = legacy_create(44100);
                                    metronome_core_set_sound(n, METRONOME_SOUND_ACCENT, A.data(), (int)A.size());
                                    metronome_core_set_sound(n, METRONOME_SOUND_CLICK, C.data(), (int)C.size());
                                    legacy_set_sound(l, METRONOME_SOUND_ACCENT, A.data(), (int)A.size());
                                    legacy_set_sound(l, METRONOME_SOUND_CLICK, C.data(), (int)C.size());
                                    if (si % 2 == 0) {  // half of the cases leave the subdivision sound empty (falls back to the regular beat)
                                        metronome_core_set_sound(n, METRONOME_SOUND_SUB, sub.data(), (int)sub.size());
                                        legacy_set_sound(l, METRONOME_SOUND_SUB, sub.data(), (int)sub.size());
                                    }
                                    const auto& s = subdivisions[si];
                                    metronome_core_start(n, bpm, beats, unit, acc, s.data(), (int)s.size());
                                    legacy_start(l, bpm, beats, unit, acc, s.data(), (int)s.size());
                                    const int total = 44100 * 6;  // 6 seconds
                                    std::vector<float> bn, bl;
                                    int on[32], in[32], ol[32], il[32];
                                    bool ok = true;
                                    long rendered = 0;
                                    while (rendered < total && ok) {
                                        int chunk = perBeat ? metronome_core_next_beat_frames(n) : 512;
                                        if (perBeat && legacy_next_beat_frames(l) != chunk) { ok = false; break; }
                                        bn.assign(chunk, 0); bl.assign(chunk, 0);
                                        const int en = metronome_core_render(n, bn.data(), chunk, on, in, 32);
                                        const int el = legacy_render(l, bl.data(), chunk, ol, il, 32);
                                        if (en != el) { ok = false; break; }
                                        for (int e = 0; e < en; ++e) if (on[e] != ol[e] || in[e] != il[e]) { ok = false; }
                                        for (int i = 0; i < chunk; ++i) if (bn[i] != bl[i]) { ok = false; break; }
                                        rendered += chunk;
                                    }
                                    ++cases;
                                    if (!ok) {
                                        ++bad;
                                        if (bad <= 5) std::printf("  golden mismatch bpm=%.0f unit=%d beats=%d acc=%d sub#%zu long=%d perBeat=%d\n", bpm, unit, beats, acc, si, longSounds, perBeat);
                                    }
                                    metronome_core_destroy(n);
                                    legacy_destroy(l);
                                }
                            }
                        }
                    }
                }
            }
        }
        CHECK(bad == 0, "golden: %d of %d cases differ from legacy", bad, cases);
        std::printf("golden: %d cases compared\n", cases);
    }

    // 11. Step table: sounds at one position are summed; different beats use different slots; two-bar table; beat_indices still wrap per measure
    {
        MetronomeCore* c = metronome_core_create(44100);
        float k[10], sn[10], h[10];
        for (int i = 0; i < 10; ++i) { k[i] = 0.4f; sn[i] = 0.3f; h[i] = 0.1f; }
        metronome_core_set_slot(c, 3, k, 10, 0, 0);   // kick
        metronome_core_set_slot(c, 4, sn, 10, 0, 0);  // snare
        metronome_core_set_slot(c, 5, h, 10, 0, 0);   // hi-hat
        // Two bars of 4/4. Bar 1: kick+hat / snare+hat ... Bar 2, beat 4 (beat 7): snare only, with a soft hat on the half beat
        const MetronomeStep steps[] = {
            {0, 0.0, 3, 1.0f}, {0, 0.0, 5, 1.0f}, {1, 0.0, 4, 1.0f}, {1, 0.0, 5, 1.0f},
            {2, 0.0, 3, 1.0f}, {2, 0.0, 5, 1.0f}, {3, 0.0, 4, 1.0f}, {3, 0.0, 5, 1.0f},
            {4, 0.0, 3, 1.0f}, {5, 0.0, 4, 1.0f}, {6, 0.0, 3, 1.0f}, {7, 0.0, 4, 0.5f}, {7, 0.5, 5, 0.5f},
        };
        metronome_core_start_pattern(c, 120, 4, 4, 8, steps, 13);  // 22050 frames per beat
        std::vector<float> buf(22050 * 8);
        int off[16], idx[16];
        const int n = metronome_core_render(c, buf.data(), (int)buf.size(), off, idx, 16);
        CHECK(n == 8, "8 beat events, got %d", n);
        bool idxOk = true;
        for (int i = 0; i < n; ++i) if (idx[i] != i % 4 || off[i] != i * 22050) idxOk = false;
        CHECK(idxOk, "beat indices wrap at 4");
        CHECK(std::fabs(buf[0] - 0.5f) < 1e-6, "kick+hat: %f", buf[0]);
        CHECK(std::fabs(buf[22050] - 0.4f) < 1e-6, "snare+hat: %f", buf[22050]);
        CHECK(std::fabs(buf[22050 * 4] - 0.4f) < 1e-6, "bar 2 kick only: %f", buf[22050 * 4]);
        CHECK(std::fabs(buf[22050 * 7] - 0.15f) < 1e-6, "bar 2 beat 4 snare at half gain: %f", buf[22050 * 7]);
        CHECK(std::fabs(buf[22050 * 7 + 11025] - 0.05f) < 1e-6, "bar 2 half-beat hat: %f", buf[22050 * 7 + 11025]);
        // second pass: loops from the top
        std::vector<float> more(10);
        metronome_core_render(c, more.data(), 10, nullptr, nullptr, 0);
        CHECK(std::fabs(more[0] - 0.5f) < 1e-6, "pattern loops: %f", more[0]);
        metronome_core_destroy(c);
    }

    // 12. Choke group: a new sound of the group fades the old one to 0 within 30 ms; other groups are untouched
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> open(44100, 0.5f), closed(100, 0.2f), other(44100, 0.1f);
        metronome_core_set_slot(c, 1, open.data(), 44100, 0, 7);
        metronome_core_set_slot(c, 2, closed.data(), 100, 0, 7);
        metronome_core_set_slot(c, 3, other.data(), 44100, 0, 0);
        const MetronomeStep steps[] = {{0, 0.0, 1, 1.0f}, {0, 0.0, 3, 1.0f}, {0, 0.5, 2, 1.0f}};
        metronome_core_start_pattern(c, 120, 1, 4, 1, steps, 3);
        std::vector<float> buf(22050);
        metronome_core_render(c, buf.data(), 22050, nullptr, nullptr, 0);
        CHECK(std::fabs(buf[11000] - 0.6f) < 1e-6, "before choke open+other: %f", buf[11000]);
        CHECK(std::fabs(buf[11025] - (0.5f + 0.2f + 0.1f)) < 1e-5, "choke starts after this frame: %f", buf[11025]);
        CHECK(std::fabs(buf[11025 + 661] - (0.1f + 0.25f)) < 0.01f, "half faded at 15 ms (closed hat already over): %f", buf[11025 + 661]);
        CHECK(std::fabs(buf[11025 + 1400] - 0.1f) < 1e-5, "open gone after 30 ms, other untouched: %f", buf[11025 + 1400]);
        metronome_core_destroy(c);
    }

    // 12b. One-way choke (choke_group < 0): closed hats do not cut each other (exactly the sum of both); closed cuts open; open cuts open
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> closed(20000, 0.2f), open(44100, 0.5f);
        metronome_core_set_slot(c, 1, closed.data(), 20000, 0, -7);
        metronome_core_set_slot(c, 2, open.data(), 44100, 0, 7);
        // Beat 0: closed @0 and @0.25 (frame 5512). Beat 1: open @0, closed @0.5
        const MetronomeStep steps[] = {{0, 0.0, 1, 1.0f}, {0, 0.25, 1, 1.0f}, {1, 0.0, 2, 1.0f}, {1, 0.5, 1, 1.0f}};
        metronome_core_start_pattern(c, 120, 2, 4, 2, steps, 4);
        std::vector<float> buf(44100);
        metronome_core_render(c, buf.data(), 44100, nullptr, nullptr, 0);
        CHECK(std::fabs(buf[5512 + 3000] - 0.4f) < 1e-6, "closed hats overlap, not choked: %f", buf[5512 + 3000]);
        CHECK(std::fabs(buf[20000 + 100] - 0.2f) < 1e-6, "second closed hat keeps ringing to its end: %f", buf[20000 + 100]);
        // Beat 1 starts at 22050: open 0.5 + the rest of the second closed hat (which ends at 5512+20000=25512)
        CHECK(std::fabs(buf[22050 + 100] - 0.7f) < 1e-6, "open + tail of closed (open does not choke closed): %f", buf[22050 + 100]);
        const int ch = 22050 + 11025;  // closed @0.5 cuts the open one
        CHECK(std::fabs(buf[ch + 1400] - 0.2f) < 1e-5, "open choked by closed within 30 ms, closed sounds: %f", buf[ch + 1400]);
        metronome_core_destroy(c);
        // open after open: members of the same group still cut each other
        c = metronome_core_create(44100);
        metronome_core_set_slot(c, 2, open.data(), 44100, 0, 7);
        const MetronomeStep oo[] = {{0, 0.0, 2, 1.0f}, {0, 0.5, 2, 1.0f}};
        metronome_core_start_pattern(c, 120, 1, 4, 1, oo, 2);
        std::vector<float> b2(22050);
        metronome_core_render(c, b2.data(), 22050, nullptr, nullptr, 0);
        CHECK(std::fabs(b2[11025 + 1400] - 0.5f) < 1e-5, "open chokes open: %f", b2[11025 + 1400]);
        metronome_core_destroy(c);
    }

    // 13. Lead time: the vowel lands on the beat; leads cross beats; playback opens with a lead-in (full consonant, beat 0 after it); a lead longer than a beat does not crash
    {
        MetronomeCore* c = metronome_core_create(44100);
        // Sound: first 200 frames 0.1 (consonant), then 0.5 (vowel)
        std::vector<float> word(1000, 0.5f);
        for (int i = 0; i < 200; ++i) word[i] = 0.1f;
        metronome_core_set_slot(c, 4, word.data(), 1000, 200, 1);
        const MetronomeStep steps[] = {{0, 0.0, 4, 1.0f}, {1, 0.0, 4, 1.0f}, {1, 0.5, 4, 1.0f}};
        metronome_core_start_pattern(c, 120, 2, 4, 2, steps, 3);
        std::vector<float> buf(22050 * 4);
        metronome_core_render(c, buf.data(), (int)buf.size(), nullptr, nullptr, 0);
        const int L = 200;  // lead-in
        CHECK(std::fabs(buf[0] - 0.1f) < 1e-6, "lead-in: first word starts with its consonant: %f", buf[0]);
        CHECK(std::fabs(buf[L] - 0.5f) < 1e-6, "vowel on beat 0 after the lead-in: %f", buf[L]);
        CHECK(std::fabs(buf[L + 22050 - 200] - 0.1f) < 1e-6, "consonant 200 frames before beat 1: %f", buf[L + 22050 - 200]);
        CHECK(std::fabs(buf[L + 22050] - 0.5f) < 1e-6, "vowel on beat 1: %f", buf[L + 22050]);
        CHECK(std::fabs(buf[L + 22050 + 11025 - 200] - 0.1f) < 1e-6, "in-beat lead: %f", buf[L + 22050 + 11025 - 200]);
        CHECK(std::fabs(buf[L + 22050 * 2 - 200] - 0.1f) < 1e-6, "second bar: lead crosses from bar 1 beat 2 to bar 2 beat 1: %f", buf[L + 22050 * 2 - 200]);
        // a lead longer than one beat
        std::vector<float> longLead(60000, 0.3f);
        metronome_core_set_slot(c, 5, longLead.data(), 60000, 50000, 0);
        const MetronomeStep s2[] = {{0, 0.0, 5, 1.0f}};
        metronome_core_start_pattern(c, 120, 1, 4, 1, s2, 1);
        std::vector<float> b2(22050 * 3);
        metronome_core_render(c, b2.data(), (int)b2.size(), nullptr, nullptr, 0);
        // Every beat triggers more than a full beat early and overlaps the previous one. Callers should keep leads much shorter; this only checks that it plays and does not crash.
        CHECK(b2[0] > 0.29f && b2[0] <= 0.9f && b2[22050] > 0.29f && b2[22050] <= 0.9f, "lead longer than a beat still plays: %f %f", b2[0], b2[22050]);
        metronome_core_destroy(c);
    }

    // 13b. Beat limit: the lead of the next bar's beat 0 no longer reaches into the last beat; the last tail plays out; finished
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> word(30000, 0.5f);  // a word longer than one beat (22050)
        for (int i = 0; i < 200; ++i) word[i] = 0.1f;
        metronome_core_set_slot(c, 4, word.data(), 30000, 200, 0);
        const MetronomeStep steps[] = {{0, 0.0, 4, 1.0f}, {1, 0.0, 4, 1.0f}};
        metronome_core_start_pattern(c, 120, 2, 4, 2, steps, 2);
        metronome_core_set_beat_limit(c, 2);
        const int L = 200;
        std::vector<float> buf(22050 * 4);
        metronome_core_render(c, buf.data(), (int)buf.size(), nullptr, nullptr, 0);
        // The word on beat 1 (the last beat) starts at L + 22050 - 200 and is 30000 long, so it ends at L + 22050 - 200 + 30000
        const int end = L + 22050 - 200 + 30000;
        CHECK(std::fabs(buf[L + 22050 * 2 - 200] - 0.5f) < 1e-6, "no next-bar consonant crossing into the last beat (only the ringing word): %f", buf[L + 22050 * 2 - 200]);
        CHECK(std::fabs(buf[end - 10] - 0.5f) < 1e-6, "last word's tail keeps ringing past the bar: %f", buf[end - 10]);
        CHECK(buf[end + 10] == 0.0f && buf[22050 * 4 - 1] == 0.0f, "silence after the tail, nothing new triggered: %f", buf[end + 10]);
        CHECK(metronome_core_finished(c) == 1, "finished after the tail");
        metronome_core_start_pattern(c, 120, 2, 4, 2, steps, 2);
        CHECK(metronome_core_finished(c) == 0, "start clears the limit");
        metronome_core_destroy(c);
    }

    // 13c. Choke at the vowel: when a word with a lead time is triggered (consonant), the previous word keeps ringing; it fades over 30 ms from the vowel (the beat)
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> word(30000, 0.5f);  // longer than one beat; the first 2000 frames are the consonant at 0.1
        for (int i = 0; i < 2000; ++i) word[i] = 0.1f;
        metronome_core_set_slot(c, 4, word.data(), 30000, 2000, 1);
        const MetronomeStep steps[] = {{0, 0.0, 4, 1.0f}, {1, 0.0, 4, 1.0f}};
        metronome_core_start_pattern(c, 120, 2, 4, 2, steps, 2);
        std::vector<float> buf(22050 * 3);
        metronome_core_render(c, buf.data(), (int)buf.size(), nullptr, nullptr, 0);
        const int L = 2000;  // lead-in
        // The word on beat 1 starts its consonant at L + 22050 - 2000. The word on beat 0 is still in its vowel (0.5) and must not be cut: sum = 0.5 + 0.1
        CHECK(std::fabs(buf[L + 22050 - 1000] - 0.6f) < 1e-5, "old word keeps ringing under the new consonant: %f", buf[L + 22050 - 1000]);
        // The choke starts on beat 1 (the vowel). After 30 ms the old word is gone and only the new one (0.5) is left
        CHECK(std::fabs(buf[L + 22050 - 1] - 0.6f) < 1e-5, "still both right before the vowel: %f", buf[L + 22050 - 1]);
        CHECK(std::fabs(buf[L + 22050 + 1400] - 0.5f) < 1e-5, "old word faded out 30 ms after the vowel: %f", buf[L + 22050 + 1400]);
        CHECK(buf[L + 22050 + 600] > 0.5f && buf[L + 22050 + 600] < 1.0f, "fading in between: %f", buf[L + 22050 + 600]);
        metronome_core_destroy(c);
    }

    // 14. 32 voices at once; beyond that the oldest is dropped
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> s(100000, 0.01f);
        metronome_core_set_slot(c, 0, s.data(), 100000, 0, 0);
        std::vector<MetronomeStep> steps;
        for (int i = 0; i < 40; ++i) steps.push_back({0, i * 0.02, 0, 1.0f});  // 40 triggers in one beat
        metronome_core_start_pattern(c, 120, 1, 4, 1, steps.data(), 40);
        std::vector<float> buf(22050);
        metronome_core_render(c, buf.data(), 22050, nullptr, nullptr, 0);
        CHECK(std::fabs(buf[22049] - 0.32f) < 1e-4, "32 voices cap: %f", buf[22049]);
        metronome_core_destroy(c);
    }

    // 15. Invalid steps are ignored without crashing: slot, pos or beat out of range, gain 0 or NaN
    {
        MetronomeCore* c = MakeCore(10, 10, 10);
        const MetronomeStep steps[] = {
            {0, 0.0, 99, 1.0f}, {0, 1.0, 1, 1.0f}, {0, -0.1, 1, 1.0f}, {5, 0.0, 1, 1.0f}, {0, 0.0, -1, 1.0f},
            {0, 0.0, 1, 0.0f}, {0, 0.0, 1, NAN}, {0, 0.5, 1, 1.0f}};
        metronome_core_start_pattern(c, 120, 4, 4, 4, steps, 8);
        std::vector<float> buf(22050);
        metronome_core_render(c, buf.data(), 22050, nullptr, nullptr, 0);
        CHECK(buf[0] == 0.0f && std::fabs(buf[11025] - 0.25f) < 1e-6, "only the valid step plays: %f %f", buf[0], buf[11025]);
        metronome_core_destroy(c);
    }

    // 16. Headroom: three sounds whose peaks add up to 0.9 do not reach the limiter (output equals the plain sum)
    {
        MetronomeCore* c = metronome_core_create(44100);
        std::vector<float> a(10, 0.4f), b(10, 0.3f), d(10, 0.2f);
        metronome_core_set_slot(c, 0, a.data(), 10, 0, 0);
        metronome_core_set_slot(c, 1, b.data(), 10, 0, 0);
        metronome_core_set_slot(c, 2, d.data(), 10, 0, 0);
        const MetronomeStep steps[] = {{0, 0.0, 0, 1.0f}, {0, 0.0, 1, 1.0f}, {0, 0.0, 2, 1.0f}};
        metronome_core_start_pattern(c, 120, 1, 4, 1, steps, 3);
        float v[4];
        metronome_core_render(c, v, 4, nullptr, nullptr, 0);
        CHECK(std::fabs(v[0] - 0.9f) < 1e-6, "sum 0.9 passes untouched: %f", v[0]);
        metronome_core_destroy(c);
    }

    // 17. The same click pattern written as a step table for start_pattern matches the earlier implementation's start() sample for sample
    // (typical click lengths, all 8 subdivisions, many tempos and meters, accent on and off, both ways of rendering)
    {
        const std::vector<std::vector<double>> subdivisions = {
            {}, {0.5}, {1.0 / 3, 2.0 / 3}, {0.25, 0.5, 0.75}, {0.5, 0.75}, {0.25, 0.5}, {0.75}, {0.25}};
        const std::vector<float> accent = Tone(4400, 0.6f, 50), click = Tone(3500, 0.4f, 70), sub = Tone(2600, 0.3f, 90);
        int cases = 0, bad = 0;
        for (double bpm : {30.0, 60.0, 97.0, 120.0, 183.0, 240.0, 300.0}) {
            for (int unit : {2, 4, 8, 16}) {
                for (int beats : {1, 2, 3, 4, 5, 7, 12}) {
                    for (int acc : {0, 1}) {
                        for (const auto& subs : subdivisions) {
                            for (int perBeat : {0, 1}) {
                                MetronomeCore* n = metronome_core_create(44100);
                                LegacyCore* l = legacy_create(44100);
                                metronome_core_set_slot(n, 0, accent.data(), (int)accent.size(), 0, 0);
                                metronome_core_set_slot(n, 1, click.data(), (int)click.size(), 0, 0);
                                metronome_core_set_slot(n, 2, sub.data(), (int)sub.size(), 0, 0);
                                legacy_set_sound(l, METRONOME_SOUND_ACCENT, accent.data(), (int)accent.size());
                                legacy_set_sound(l, METRONOME_SOUND_CLICK, click.data(), (int)click.size());
                                legacy_set_sound(l, METRONOME_SOUND_SUB, sub.data(), (int)sub.size());
                                // the step table a click-only metronome uses
                                std::vector<MetronomeStep> table;
                                for (int b = 0; b < beats; ++b) {
                                    table.push_back({b, 0.0, (acc && b == 0) ? 0 : 1, 1.0f});
                                    for (double p : subs) table.push_back({b, p, 2, 1.0f});
                                }
                                metronome_core_start_pattern(n, bpm, beats, unit, beats, table.data(), (int)table.size());
                                legacy_start(l, bpm, beats, unit, acc, subs.data(), (int)subs.size());
                                std::vector<float> bn, bl;
                                int on[32], in[32], ol[32], il[32];
                                bool ok = true;
                                long rendered = 0;
                                while (rendered < 44100 * 4 && ok) {
                                    const int chunk = perBeat ? metronome_core_next_beat_frames(n) : 700;
                                    if (perBeat && legacy_next_beat_frames(l) != chunk) { ok = false; break; }
                                    bn.assign(chunk, 0); bl.assign(chunk, 0);
                                    const int en = metronome_core_render(n, bn.data(), chunk, on, in, 32);
                                    const int el = legacy_render(l, bl.data(), chunk, ol, il, 32);
                                    if (en != el) { ok = false; break; }
                                    for (int e = 0; e < en; ++e) if (on[e] != ol[e] || in[e] != il[e]) ok = false;
                                    for (int i = 0; i < chunk; ++i) if (bn[i] != bl[i]) { ok = false; break; }
                                    rendered += chunk;
                                }
                                ++cases;
                                if (!ok && ++bad <= 5) std::printf("  pattern-vs-legacy mismatch bpm=%.0f unit=%d beats=%d acc=%d subs=%zu perBeat=%d\n", bpm, unit, beats, acc, subs.size(), perBeat);
                                metronome_core_destroy(n);
                                legacy_destroy(l);
                            }
                        }
                    }
                }
            }
        }
        CHECK(bad == 0, "click pattern via start_pattern: %d of %d cases differ from legacy", bad, cases);
        std::printf("click pattern vs legacy: %d cases compared\n", cases);
    }

    std::printf(failures == 0 ? "metronome_core: all tests passed\n" : "metronome_core: %d failure(s)\n", failures);
    return failures == 0 ? 0 : 1;
}
