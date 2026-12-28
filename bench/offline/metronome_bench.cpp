// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Long-run beat timing test of the metronome core: the recorder. See the bench README.
//
// Links only the core (include/metronome_core.h + src/metronome_core.cpp). No changes to the core, no third-party code.
//
// Two modes:
//
// 1) Record beat positions (default). Renders `seconds` seconds offline and writes two lists of little-endian int64:
//      <out>.beats.i64   start frame of every beat as reported by metronome_core_render (beat_offsets), as global frame numbers
//      <out>.clicks.i64  start frame of every click (subdivisions included) found in the rendered waveform
//    How clicks are found: every sound slot holds a single-sample impulse (0.8 for beats, 0.4 for subdivisions,
//    both below the 0.9 limiter knee, so they pass unchanged). Every other output frame is 0, so a non-zero frame
//    is the start of a click: the detection error is 0 samples by construction. The amplitude tells beats from subdivisions.
//    Self-checks: each beat in the waveform matches a reported beat event one to one, and there are exactly
//    (clicks per beat - 1) subdivisions between two beats. Block sizes: a fixed-seed pseudo-random sequence (1-4096 frames).
//    Prints one line of JSON (setup, counts, check results, time taken). Statistics are done by analyze.py.
//
// 2) Export a WAV (--wav). Loads real sounds (16-bit mono WAV), renders a 16-bit mono WAV and writes the reported
//    beats to <out>.beats.i64 as the known answer for the self-test of the recording analysis (analyze_recording.py).
//    Writes to disk while rendering, so an hour takes little memory.
//
// To compile, see run.sh.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "metronome_core.h"

namespace {

constexpr float kBeatAmp = 0.8f;
constexpr float kSubAmp = 0.4f;
constexpr int kMaxBlock = 4096;
constexpr int kMaxEvents = 64;

[[noreturn]] void Die(const std::string& msg) {
    std::fprintf(stderr, "metronome_bench: %s\n", msg.c_str());
    std::exit(2);
}

// Subdivision positions: the same double literals the app and the web page use
std::vector<double> Positions(const std::string& sub) {
    if (sub == "none") return {};
    if (sub == "eighths") return {1.0 / 2};
    if (sub == "triplets") return {1.0 / 3, 2.0 / 3};
    if (sub == "sixteenths") return {1.0 / 4, 1.0 / 2, 3.0 / 4};
    Die("unknown --sub " + sub + " (none|eighths|triplets|sixteenths)");
}

// Click step table: one beat sound at the top of each beat, one subdivision sound at each position
std::vector<MetronomeStep> ClickSteps(int beats, bool accent, const std::vector<double>& subs) {
    std::vector<MetronomeStep> steps;
    for (int b = 0; b < beats; ++b) {
        steps.push_back({b, 0.0, (accent && b == 0) ? METRONOME_SOUND_ACCENT : METRONOME_SOUND_CLICK, 1.0f});
        for (double p : subs) steps.push_back({b, p, METRONOME_SOUND_SUB, 1.0f});
    }
    return steps;
}

struct Writer {
    FILE* f = nullptr;
    std::vector<int64_t> buf;
    explicit Writer(const std::string& path) {
        f = std::fopen(path.c_str(), "wb");
        if (f == nullptr) Die("cannot write " + path);
    }
    void Put(int64_t v) {
        buf.push_back(v);  // assumes a little-endian machine (arm64, x86_64)
        if (buf.size() >= 65536) Flush();
    }
    void Flush() {
        if (!buf.empty() && std::fwrite(buf.data(), sizeof(int64_t), buf.size(), f) != buf.size()) Die("write failed");
        buf.clear();
    }
    ~Writer() {
        Flush();
        std::fclose(f);
    }
};

// Block sizes from a fixed seed (1-4096)
struct Blocks {
    uint64_t s;
    int fixed;
    int Next() {
        if (fixed > 0) return fixed;
        s = s * 6364136223846793005ULL + 1442695040888963407ULL;
        return 1 + static_cast<int>((s >> 33) % kMaxBlock);
    }
};

// 16-bit mono PCM WAV to float
std::vector<float> ReadWav16(const std::string& path, int* rate) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (f == nullptr) Die("cannot read " + path);
    std::vector<unsigned char> d;
    unsigned char tmp[65536];
    size_t n;
    while ((n = std::fread(tmp, 1, sizeof tmp, f)) > 0) d.insert(d.end(), tmp, tmp + n);
    std::fclose(f);
    auto u16 = [&](size_t o) { return static_cast<unsigned>(d[o] | (d[o + 1] << 8)); };
    auto u32 = [&](size_t o) { return static_cast<uint32_t>(d[o] | (d[o + 1] << 8) | (d[o + 2] << 16) | (static_cast<uint32_t>(d[o + 3]) << 24)); };
    if (d.size() < 12 || std::memcmp(d.data(), "RIFF", 4) != 0 || std::memcmp(d.data() + 8, "WAVE", 4) != 0) Die(path + ": not a WAV");
    int channels = 0, bits = 0;
    for (size_t o = 12; o + 8 <= d.size();) {
        const uint32_t len = u32(o + 4);
        if (std::memcmp(d.data() + o, "fmt ", 4) == 0) {
            if (u16(o + 8) != 1) Die(path + ": only PCM WAV supported");
            channels = static_cast<int>(u16(o + 10));
            *rate = static_cast<int>(u32(o + 12));
            bits = static_cast<int>(u16(o + 22));
        } else if (std::memcmp(d.data() + o, "data", 4) == 0) {
            if (channels != 1 || bits != 16) Die(path + ": only 16-bit mono supported");
            std::vector<float> pcm(len / 2);
            for (size_t i = 0; i < pcm.size(); ++i) pcm[i] = static_cast<int16_t>(u16(o + 8 + 2 * i)) / 32768.0f;
            return pcm;
        }
        o += 8 + len + (len & 1);
    }
    Die(path + ": no data chunk");
}

// Same algorithm as resampleLinear in the browser code (used when the output rate is not 44100)
std::vector<float> ResampleLinear(const std::vector<float>& pcm, int from, int to) {
    if (from == to || pcm.empty()) return pcm;
    const size_t n = std::max<size_t>(1, static_cast<size_t>(std::llround(static_cast<double>(pcm.size()) * to / from)));
    std::vector<float> out(n);
    const double step = static_cast<double>(from) / to;
    for (size_t i = 0; i < n; ++i) {
        const double x = i * step;
        const size_t a = static_cast<size_t>(std::floor(x));
        const size_t b = std::min(a + 1, pcm.size() - 1);
        out[i] = a >= pcm.size() ? 0.0f : static_cast<float>(pcm[a] + (pcm[b] - pcm[a]) * (x - a));
    }
    return out;
}

void WavHeader(FILE* f, int rate, uint32_t frames) {
    auto u32 = [f](uint32_t v) { const unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)}; std::fwrite(b, 1, 4, f); };
    auto u16 = [f](uint16_t v) { const unsigned char b[2] = {(unsigned char)v, (unsigned char)(v >> 8)}; std::fwrite(b, 1, 2, f); };
    const uint32_t data_bytes = frames * 2;
    std::fwrite("RIFF", 1, 4, f); u32(36 + data_bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(1); u32(static_cast<uint32_t>(rate)); u32(static_cast<uint32_t>(rate) * 2); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(data_bytes);
}

struct Args {
    int rate = 44100;
    int bpm = 120;
    int beats = 4;
    std::string sub = "none";
    double seconds = 3600;
    std::string out;
    uint64_t seed = 1;
    int block = 0;           // > 0 = fixed block size
    std::string wav;         // WAV export mode
    std::string sound_dir;   // directory with accent.wav / click.wav / sub.wav
    bool accent = false;
};

Args Parse(int argc, char** argv) {
    Args a;
    for (int i = 1; i < argc; ++i) {
        const std::string k = argv[i];
        auto v = [&]() -> std::string {
            if (i + 1 >= argc) Die("missing value for " + k);
            return argv[++i];
        };
        if (k == "--rate") a.rate = std::atoi(v().c_str());
        else if (k == "--bpm") a.bpm = std::atoi(v().c_str());
        else if (k == "--beats") a.beats = std::atoi(v().c_str());
        else if (k == "--sub") a.sub = v();
        else if (k == "--seconds") a.seconds = std::atof(v().c_str());
        else if (k == "--out") a.out = v();
        else if (k == "--seed") a.seed = std::strtoull(v().c_str(), nullptr, 10);
        else if (k == "--block") a.block = std::atoi(v().c_str());
        else if (k == "--wav") a.wav = v();
        else if (k == "--sound-dir") a.sound_dir = v();
        else if (k == "--accent") a.accent = true;
        else Die("unknown argument " + k);
    }
    if (a.out.empty()) Die("--out <prefix> is required");
    if (a.rate <= 0 || a.bpm <= 0 || a.beats <= 0 || !(a.seconds > 0) || a.block < 0 || a.block > kMaxBlock) Die("bad arguments");
    return a;
}

int RecordClicks(const Args& a) {
    const std::vector<double> subs = Positions(a.sub);
    const int per_beat = 1 + static_cast<int>(subs.size());
    MetronomeCore* core = metronome_core_create(a.rate);
    const float beat_pcm[1] = {kBeatAmp};
    const float sub_pcm[1] = {kSubAmp};
    metronome_core_set_slot(core, METRONOME_SOUND_ACCENT, beat_pcm, 1, 0, 0);
    metronome_core_set_slot(core, METRONOME_SOUND_CLICK, beat_pcm, 1, 0, 0);
    metronome_core_set_slot(core, METRONOME_SOUND_SUB, sub_pcm, 1, 0, 0);
    const std::vector<MetronomeStep> steps = ClickSteps(a.beats, false, subs);
    metronome_core_start_pattern(core, a.bpm, a.beats, 4, a.beats, steps.data(), static_cast<int>(steps.size()));

    Writer beats_out(a.out + ".beats.i64");
    Writer clicks_out(a.out + ".clicks.i64");
    const int64_t total = static_cast<int64_t>(std::llround(a.seconds * a.rate));
    std::vector<float> buf(kMaxBlock);
    int offsets[kMaxEvents], indices[kMaxEvents];
    Blocks blocks{a.seed, a.block};

    int64_t beats = 0, clicks = 0, mismatches = 0, bad_amp = 0, bad_grouping = 0, blocks_rendered = 0, overflow = 0;
    int64_t subs_since_beat = -1;  // no subdivisions before the first beat
    std::vector<int64_t> pending_events;  // beats reported by the core but not yet found in the waveform (in order within a block)
    const auto t0 = std::chrono::steady_clock::now();
    for (int64_t done = 0; done < total;) {
        const int n = static_cast<int>(std::min<int64_t>(blocks.Next(), total - done));
        const int ev = metronome_core_render(core, buf.data(), n, offsets, indices, kMaxEvents);
        ++blocks_rendered;
        if (ev >= kMaxEvents) ++overflow;  // a 4096-frame block never holds this many beats; if it did, events may have been lost
        size_t next_ev = 0;
        for (int i = 0; i < n; ++i) {
            const bool is_event = next_ev < static_cast<size_t>(ev) && offsets[next_ev] == i;
            const float x = buf[i];
            const int64_t frame = done + i;
            if (x != 0.0f) {
                clicks_out.Put(frame);
                ++clicks;
                if (x == kBeatAmp) {
                    if (!is_event) ++mismatches;  // a beat in the waveform that the core did not report
                    if (subs_since_beat >= 0 && subs_since_beat != per_beat - 1) ++bad_grouping;
                    subs_since_beat = 0;
                } else if (x == kSubAmp) {
                    ++subs_since_beat;
                } else {
                    ++bad_amp;  // two clicks on one frame, or an altered value: must not happen
                }
            }
            if (is_event) {
                beats_out.Put(frame);
                ++beats;
                if (x != kBeatAmp) ++mismatches;  // the core reported a beat but the waveform has none on that frame
                ++next_ev;
            }
        }
        done += n;
    }
    const double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    metronome_core_destroy(core);
    const bool ok = mismatches == 0 && bad_amp == 0 && bad_grouping == 0 && overflow == 0 && beats > 0;
    std::printf("{\"rate\":%d,\"bpm\":%d,\"sub\":\"%s\",\"per_beat\":%d,\"seconds\":%.0f,\"frames\":%lld,"
                "\"block\":\"%s\",\"seed\":%llu,\"blocks\":%lld,\"beats\":%lld,\"clicks\":%lld,"
                "\"event_waveform_mismatches\":%lld,\"bad_amplitude\":%lld,\"bad_grouping\":%lld,\"event_overflow\":%lld,"
                "\"checks_ok\":%s,\"render_seconds\":%.2f}\n",
                a.rate, a.bpm, a.sub.c_str(), per_beat, a.seconds, static_cast<long long>(total),
                a.block > 0 ? "fixed" : "random1-4096", static_cast<unsigned long long>(a.seed), static_cast<long long>(blocks_rendered),
                static_cast<long long>(beats), static_cast<long long>(clicks), static_cast<long long>(mismatches),
                static_cast<long long>(bad_amp), static_cast<long long>(bad_grouping), static_cast<long long>(overflow),
                ok ? "true" : "false", elapsed);
    return ok ? 0 : 1;
}

int ExportWav(const Args& a) {
    if (a.sound_dir.empty()) Die("--wav needs --sound-dir (accent.wav / click.wav / sub.wav)");
    const std::vector<double> subs = Positions(a.sub);
    MetronomeCore* core = metronome_core_create(a.rate);
    const char* names[3] = {"accent.wav", "click.wav", "sub.wav"};  // slots 0 / 1 / 2
    for (int s = 0; s < 3; ++s) {
        int rate = 0;
        const std::vector<float> pcm = ReadWav16(a.sound_dir + "/" + names[s], &rate);
        const std::vector<float> res = ResampleLinear(pcm, rate, a.rate);
        metronome_core_set_slot(core, s, res.data(), static_cast<int>(res.size()), 0, 0);
    }
    const std::vector<MetronomeStep> steps = ClickSteps(a.beats, a.accent, subs);
    metronome_core_start_pattern(core, a.bpm, a.beats, 4, a.beats, steps.data(), static_cast<int>(steps.size()));

    const int64_t total = static_cast<int64_t>(std::llround(a.seconds * a.rate));
    if (total * 2 + 36 > 0xFFFFFFFFLL) Die("WAV too long for a 32-bit RIFF size");
    FILE* f = std::fopen(a.wav.c_str(), "wb");
    if (f == nullptr) Die("cannot write " + a.wav);
    WavHeader(f, a.rate, static_cast<uint32_t>(total));
    Writer beats_out(a.out + ".beats.i64");
    std::vector<short> buf(kMaxBlock);
    int offsets[kMaxEvents], indices[kMaxEvents];
    Blocks blocks{a.seed, a.block};
    int64_t beats = 0;
    for (int64_t done = 0; done < total;) {
        const int n = static_cast<int>(std::min<int64_t>(blocks.Next(), total - done));
        const int ev = metronome_core_render_s16(core, buf.data(), n, offsets, indices, kMaxEvents);
        for (int e = 0; e < ev; ++e) beats_out.Put(done + offsets[e]);
        beats += ev;
        if (std::fwrite(buf.data(), sizeof(short), n, f) != static_cast<size_t>(n)) Die("write failed");
        done += n;
    }
    std::fclose(f);
    metronome_core_destroy(core);
    std::printf("{\"wav\":\"%s\",\"rate\":%d,\"bpm\":%d,\"sub\":\"%s\",\"accent\":%s,\"seconds\":%.0f,\"frames\":%lld,\"beats\":%lld}\n",
                a.wav.c_str(), a.rate, a.bpm, a.sub.c_str(), a.accent ? "true" : "false", a.seconds,
                static_cast<long long>(total), static_cast<long long>(beats));
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const Args a = Parse(argc, argv);
    return a.wav.empty() ? RecordClicks(a) : ExportWav(a);
}
