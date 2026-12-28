// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Earlier version of the metronome rendering core, kept unchanged as the reference for the regression tests.
//
// Beat timing: a beat is sample_rate * 60 / bpm * 4 / beat_unit frames long. A floating-point accumulator
// is floored on every beat, so rounding errors do not add up. Each beat triggers its main sound (accent on
// the first beat, or the regular beat), and round(beat length * p) triggers the subdivision sounds.
//
// Mixing: each triggered sound is a voice that plays from start to end, and all voices are summed.
// Sounds longer than a beat (or dense subdivisions) overlap what follows instead of being cut with a click.
// The number of voices is capped; when full, the oldest one is dropped (normal rhythms stay far below).
// Sums above 0.9 are soft-limited so that overlapping sounds do not clip.
#include "legacy_metronome_core.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr int kMaxVoices = 16;
constexpr float kKnee = 0.9f;

struct Voice {
    int sound;
    int pos;
};

inline float SoftLimit(float x) {
    const float a = std::fabs(x);
    if (a <= kKnee) return x;
    const float over = (a - kKnee) / (1.0f - kKnee);
    const float y = kKnee + (1.0f - kKnee) * std::tanh(over);
    return x < 0 ? -y : y;
}

}  // namespace

struct MetronomeCore {
    int sample_rate = 44100;
    std::vector<float> sounds[METRONOME_SOUND_COUNT];

    // Rhythm
    int beats_per_measure = 4;
    bool accent_first_beat = true;
    std::vector<double> subdivision;
    double samples_per_beat = 44100.0 * 60.0 / 120.0;
    double accumulator = 0.0;

    // Position
    int beat = -1;             // current beat (index in the measure); -1 = not started
    int frame_in_beat = 0;     // frames already output in the current beat
    int cur_beat_frames = 0;   // length of the current beat
    int upcoming_frames = 0;   // length of the next beat (known ahead for hosts that render per beat)
    std::vector<int> sub_starts;
    size_t next_sub = 0;

    Voice voices[kMaxVoices];
    int voice_count = 0;

    int NextFrames() {
        accumulator += samples_per_beat;
        const int frames = std::max(1, static_cast<int>(std::floor(accumulator)));
        accumulator -= frames;
        return frames;
    }

    const std::vector<float>& Sound(int s) const {
        if (s == METRONOME_SOUND_SUB && sounds[s].empty()) return sounds[METRONOME_SOUND_CLICK];
        return sounds[s];
    }

    void Trigger(int s) {
        if (Sound(s).empty()) return;
        if (voice_count == kMaxVoices) {  // drop the oldest
            std::copy(voices + 1, voices + kMaxVoices, voices);
            --voice_count;
        }
        voices[voice_count++] = Voice{s, 0};
    }

    // Enters the next beat: fixes its length, triggers the main sound, computes the subdivision starts.
    void BeginBeat() {
        beat = (beat + 1) % beats_per_measure;
        cur_beat_frames = upcoming_frames;
        upcoming_frames = NextFrames();
        frame_in_beat = 0;
        Trigger(accent_first_beat && beat == 0 ? METRONOME_SOUND_ACCENT : METRONOME_SOUND_CLICK);
        sub_starts.clear();
        for (double p : subdivision) {
            const int start = static_cast<int>(std::lround(cur_beat_frames * p));
            if (start > 0 && start < cur_beat_frames &&
                (sub_starts.empty() || start > sub_starts.back())) {
                sub_starts.push_back(start);
            }
        }
        next_sub = 0;
    }

    float MixFrame() {
        float acc = 0.0f;
        for (int i = 0; i < voice_count;) {
            const std::vector<float>& s = Sound(voices[i].sound);
            if (voices[i].pos >= static_cast<int>(s.size())) {
                voices[i] = voices[--voice_count];  // ended: remove
                continue;
            }
            acc += s[voices[i].pos++];
            ++i;
        }
        return SoftLimit(acc);
    }

    template <typename Write>
    int Render(int count, int* offsets, int* indices, int max_events, Write write) {
        int events = 0;
        for (int i = 0; i < count; ++i) {
            if (frame_in_beat >= cur_beat_frames) {
                BeginBeat();
                if (events < max_events && offsets != nullptr && indices != nullptr) {
                    offsets[events] = i;
                    indices[events] = beat;
                }
                ++events;
            }
            while (next_sub < sub_starts.size() && frame_in_beat == sub_starts[next_sub]) {
                Trigger(METRONOME_SOUND_SUB);
                ++next_sub;
            }
            write(i, MixFrame());
            ++frame_in_beat;
        }
        return std::min(events, max_events);
    }
};

extern "C" {

MetronomeCore* metronome_core_create(int sample_rate) {
    auto* core = new MetronomeCore();
    core->sample_rate = sample_rate > 0 ? sample_rate : 44100;
    metronome_core_start(core, 120, 4, 4, 1, nullptr, 0);
    return core;
}

void metronome_core_destroy(MetronomeCore* core) { delete core; }

void metronome_core_set_sound(MetronomeCore* core, int sound, const float* pcm, int count) {
    if (core == nullptr || sound < 0 || sound >= METRONOME_SOUND_COUNT) return;
    if (pcm == nullptr || count <= 0) {
        core->sounds[sound].clear();
    } else {
        core->sounds[sound].assign(pcm, pcm + count);
    }
    core->voice_count = 0;  // drop active voices so none refers to the replaced data
}

void metronome_core_start(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                          int accent_first_beat, const double* subdivision, int subdivision_count) {
    if (core == nullptr) return;
    bpm = bpm > 0 ? bpm : 120;
    beat_unit = beat_unit > 0 ? beat_unit : 4;
    core->beats_per_measure = std::max(1, beats_per_measure);
    core->accent_first_beat = accent_first_beat != 0;
    core->subdivision.clear();
    for (int i = 0; subdivision != nullptr && i < subdivision_count; ++i) {
        if (subdivision[i] > 0.0 && subdivision[i] < 1.0) core->subdivision.push_back(subdivision[i]);
    }
    std::sort(core->subdivision.begin(), core->subdivision.end());
    core->samples_per_beat = core->sample_rate * 60.0 / bpm * 4.0 / beat_unit;
    core->accumulator = 0.0;
    core->beat = -1;
    core->frame_in_beat = 0;
    core->cur_beat_frames = 0;  // the first frame is the start of beat 0
    core->upcoming_frames = core->NextFrames();
    core->sub_starts.clear();
    core->next_sub = 0;
    core->voice_count = 0;
}

int metronome_core_next_beat_frames(const MetronomeCore* core) {
    if (core == nullptr) return 0;
    if (core->frame_in_beat >= core->cur_beat_frames) return core->upcoming_frames;
    return core->cur_beat_frames - core->frame_in_beat;
}

int metronome_core_render(MetronomeCore* core, float* out, int count,
                          int* beat_offsets, int* beat_indices, int max_events) {
    if (core == nullptr || out == nullptr || count <= 0) return 0;
    return core->Render(count, beat_offsets, beat_indices, max_events,
                        [out](int i, float v) { out[i] = v; });
}

int metronome_core_render_s16(MetronomeCore* core, short* out, int count,
                              int* beat_offsets, int* beat_indices, int max_events) {
    if (core == nullptr || out == nullptr || count <= 0) return 0;
    return core->Render(count, beat_offsets, beat_indices, max_events, [out](int i, float v) {
        out[i] = static_cast<short>(std::lround(std::clamp(v, -1.0f, 1.0f) * 32767.0f));
    });
}

}  // extern "C"
