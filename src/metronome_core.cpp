// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Metronome rendering core. The interface is documented in include/metronome_core.h.
//
// Beat timing: a beat is sample_rate * 60 / bpm * 4 / beat_unit frames long. A floating-point accumulator
// carries the fractional part from beat to beat, so rounding errors do not add up.
//
// A rhythm is a step table (beat, position, slot, gain) that is pattern_beats long and loops. On entering
// beat N the triggers for that beat are computed: the steps of beat N (position * beat length - slot lead),
// plus those steps of beat N+1 whose lead reaches back into beat N (the next beat length is already known).
// If steps on beat 0 have a lead, playback opens with a lead-in as long as the largest lead, so the start
// of the sound is not cut off. Without leads there is no lead-in.
// With set_beat_limit, only the first N beats trigger sounds and beat N+1 does not reach back. After that
// only the tails play, and finished reports when they have ended.
//
// start (accent / beat / subdivision) is converted to a step table. Its output is sample-identical to the
// earlier implementation kept in test/legacy.
//
// Mixing: each triggered sound is a voice that plays to its end with its own gain, and all voices are
// summed. Choke groups: when a member sounds, older voices of the group fade out linearly over 30 ms.
// One-way choke (choke_group < 0): the sound cuts older voices of group |g| but belongs to no group and is
// never cut itself. This is how a closed hi-hat stops an open one while closed hits do not cut each other.
// The number of voices is capped; when full, the voice at the front of the list is dropped. Normal rhythms
// stay far below the cap.
// Sums above 0.9 go through a soft limiter to avoid hard clipping. It is a safety net; the sounds
// themselves should leave headroom.
#include "metronome_core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <vector>

namespace {

constexpr int kMaxVoices = 32;
constexpr int kLegacyMaxVoices = 16;
constexpr float kKnee = 0.9f;
constexpr double kChokeSeconds = 0.030;

struct Slot {
    std::vector<float> pcm;
    int lead = 0;   // lead time (frames)
    int choke = 0;   // group it belongs to (cut by new sounds in that group); 0 = none
    int chokes = 0;  // group it cuts when it sounds; 0 = none
};

struct Voice {
    int slot;
    int pos;        // next sample to output
    float gain;
    float fade;     // gain decrease per frame; 0 = not fading
    int choke_in;   // frames until it chokes older voices (= remaining lead: the previous word rings on under the consonant); 0 = done
};

// A trigger point within the current beat
struct Trigger {
    int frame;      // frame within the beat
    int slot;
    float gain;
    int skip;       // frame of the sound to start from (used when the lead does not fit); usually 0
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
    Slot slots[METRONOME_MAX_SLOTS];
    int choke_frames = 1323;

    // Rhythm
    int beats_per_measure = 4;
    int pattern_beats = 4;
    std::vector<MetronomeStep> steps;   // invalid steps removed
    bool legacy = false;                // started via start(): an empty subdivision slot falls back to the regular beat
    double samples_per_beat = 44100.0 * 60.0 / 120.0;
    double accumulator = 0.0;
    double last_bpm = 120.0;            // tempo and beat unit of the last start (export renders from the top with them)
    int last_unit = 4;

    // Position
    int beat = -1;             // current beat (index in the measure); -1 = not started
    int pattern_pos = -1;      // current beat (index in the step table)
    int frame_in_beat = 0;     // frames already output in the current beat
    int cur_beat_frames = 0;   // length of the current beat
    int upcoming_frames = 0;   // length of the next beat (known ahead for hosts that render per beat, and for leads that cross beats)
    bool first_beat = true;    // no beat entered since the start
    int beat_limit = 0;        // preview: only this many beats trigger; 0 = no limit
    int beats_begun = 0;       // beats entered since the start
    std::vector<Trigger> triggers;
    size_t next_trigger = 0;

    Voice voices[kMaxVoices];
    int voice_count = 0;

    int NextFrames() {
        accumulator += samples_per_beat;
        const int frames = std::max(1, static_cast<int>(std::floor(accumulator)));
        accumulator -= frames;
        return frames;
    }

    // Slot actually played: with start(), an empty subdivision slot falls back to the regular beat
    int ResolveSlot(int s) const {
        if (legacy && s == METRONOME_SOUND_SUB && slots[s].pcm.empty()) return METRONOME_SOUND_CLICK;
        return s;
    }

    // Fades out the voices of a group over 30 ms, leaving `except` alone
    void Choke(int group, const Voice* except) {
        const float step = 1.0f / static_cast<float>(std::max(1, choke_frames));
        for (int i = 0; i < voice_count; ++i) {
            if (&voices[i] != except && slots[voices[i].slot].choke == group && voices[i].fade == 0.0f) {
                voices[i].fade = voices[i].gain * step;
            }
        }
    }

    void Fire(int s, float gain, int skip) {
        s = ResolveSlot(s);
        const Slot& slot = slots[s];
        if (slot.pcm.empty() || skip >= static_cast<int>(slot.pcm.size())) return;
        // The choke takes effect at the step position (trigger + remaining lead). With no lead that is right now.
        // A spoken count starts on its consonant; the previous word keeps ringing under it and is cut only when
        // the vowel arrives. Cutting at the trigger would clip the word before any count with a long lead.
        const int choke_in = slot.chokes > 0 ? std::max(0, slot.lead - skip) : 0;
        if (slot.chokes > 0 && choke_in == 0) Choke(slot.chokes, nullptr);
        const int cap = legacy ? kLegacyMaxVoices : kMaxVoices;  // 16 for start(), as in the earlier implementation; 32 for start_pattern()
        if (voice_count >= cap) {  // drop the front voice
            std::copy(voices + 1, voices + voice_count, voices);
            --voice_count;
        }
        voices[voice_count++] = Voice{s, skip, gain, 0.0f, choke_in};
    }

    // Trigger frame of a step within its beat, lead subtracted (negative = triggers in the previous beat)
    long StepFrame(const MetronomeStep& st, int beat_frames) const {
        const int s = ResolveSlot(st.slot);
        return std::lround(beat_frames * st.pos) - slots[s].lead;
    }

    // Enters the next beat: fixes its length and computes its triggers.
    void BeginBeat() {
        beat = (beat + 1) % beats_per_measure;
        pattern_pos = (pattern_pos + 1) % pattern_beats;
        cur_beat_frames = upcoming_frames;
        upcoming_frames = NextFrames();
        frame_in_beat = 0;
        triggers.clear();
        next_trigger = 0;
        ++beats_begun;
        if (beat_limit > 0 && beats_begun > beat_limit) {  // preview is over: tails only
            first_beat = false;
            return;
        }
        const bool last_beat = beat_limit > 0 && beats_begun == beat_limit;
        const int next_pos = (pattern_pos + 1) % pattern_beats;
        long last_sub = -1;  // start(): subdivisions that round to the same frame trigger once, those that round to 0 not at all
        for (const MetronomeStep& st : steps) {
            if (st.beat == pattern_pos) {
                const long f = StepFrame(st, cur_beat_frames);
                if (legacy && st.slot == METRONOME_SOUND_SUB) {
                    if (f <= 0 || f == last_sub) continue;
                    last_sub = f;
                }
                if (f >= 0) {
                    if (f < cur_beat_frames) triggers.push_back({static_cast<int>(f), st.slot, st.gain, 0});
                } else if (first_beat) {
                    // First beat after a start: there is no previous beat, so start partway into the sound
                    triggers.push_back({0, st.slot, st.gain, static_cast<int>(-f)});
                }
            }
            if (st.beat == next_pos && !last_beat) {
                // A step of the next beat whose lead reaches back into this one
                const long f = StepFrame(st, upcoming_frames);
                if (f < 0) {
                    const long here = cur_beat_frames + f;
                    if (here >= 0) {
                        triggers.push_back({static_cast<int>(here), st.slot, st.gain, 0});
                    } else {
                        // The lead is longer than a whole beat: start at the top of this one and skip what does not fit
                        triggers.push_back({0, st.slot, st.gain, static_cast<int>(-here)});
                    }
                }
            }
        }
        std::stable_sort(triggers.begin(), triggers.end(),
                         [](const Trigger& a, const Trigger& b) { return a.frame < b.frame; });
        next_trigger = 0;
        first_beat = false;
    }

    float MixFrame() {
        // Voices whose step position is reached now: choke the older voices
        for (int i = 0; i < voice_count; ++i) {
            if (voices[i].choke_in > 0 && --voices[i].choke_in == 0) Choke(slots[voices[i].slot].chokes, &voices[i]);
        }
        float acc = 0.0f;
        for (int i = 0; i < voice_count;) {
            Voice& v = voices[i];
            const std::vector<float>& s = slots[v.slot].pcm;
            if (v.pos >= static_cast<int>(s.size()) || v.gain <= 0.0f) {
                voices[i] = voices[--voice_count];  // ended or faded out: remove
                continue;
            }
            acc += s[v.pos++] * v.gain;
            if (v.fade > 0.0f) v.gain -= v.fade;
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
            while (next_trigger < triggers.size() && triggers[next_trigger].frame == frame_in_beat) {
                const Trigger& t = triggers[next_trigger];
                Fire(t.slot, t.gain, t.skip);
                ++next_trigger;
            }
            write(i, MixFrame());
            ++frame_in_beat;
        }
        return std::min(events, max_events);
    }

    void Restart(double bpm, int bpm_beats, int beat_unit) {
        bpm = bpm > 0 ? bpm : 120;
        beat_unit = beat_unit > 0 ? beat_unit : 4;
        last_bpm = bpm;
        last_unit = beat_unit;
        beats_per_measure = std::max(1, bpm_beats);
        samples_per_beat = sample_rate * 60.0 / bpm * 4.0 / beat_unit;
        accumulator = 0.0;
        beat = -1;
        pattern_pos = -1;
        frame_in_beat = 0;
        cur_beat_frames = 0;  // the first frame is the start of beat 0
        upcoming_frames = NextFrames();
        triggers.clear();
        next_trigger = 0;
        first_beat = true;
        voice_count = 0;
        beat_limit = 0;
        beats_begun = 0;
        // Lead-in: leave room for the largest lead on beat 0 so those sounds play in full
        long lead_in = 0;
        for (const MetronomeStep& st : steps) {
            if (st.beat == 0) lead_in = std::max(lead_in, -StepFrame(st, upcoming_frames));
        }
        if (lead_in > 0) {
            cur_beat_frames = static_cast<int>(lead_in);
            for (const MetronomeStep& st : steps) {
                if (st.beat != 0) continue;
                const long f = StepFrame(st, upcoming_frames);
                if (f < 0) triggers.push_back({static_cast<int>(lead_in + f), st.slot, st.gain, 0});
            }
            std::stable_sort(triggers.begin(), triggers.end(),
                             [](const Trigger& a, const Trigger& b) { return a.frame < b.frame; });
            first_beat = false;
        }
    }

    bool Finished() const {
        if (beat_limit <= 0 || voice_count > 0) return false;
        return beats_begun > beat_limit || (beats_begun == beat_limit && frame_in_beat >= cur_beat_frames);
    }
};

extern "C" {

MetronomeCore* metronome_core_create(int sample_rate) {
    auto* core = new MetronomeCore();
    core->sample_rate = sample_rate > 0 ? sample_rate : 44100;
    core->choke_frames = std::max(1, static_cast<int>(std::lround(core->sample_rate * kChokeSeconds)));
    metronome_core_start(core, 120, 4, 4, 1, nullptr, 0);
    return core;
}

void metronome_core_destroy(MetronomeCore* core) { delete core; }

void metronome_core_set_slot(MetronomeCore* core, int slot, const float* pcm, int count,
                             int lead_frames, int choke_group) {
    if (core == nullptr || slot < 0 || slot >= METRONOME_MAX_SLOTS) return;
    Slot& s = core->slots[slot];
    if (pcm == nullptr || count <= 0) {
        s.pcm.clear();
    } else {
        s.pcm.assign(pcm, pcm + count);
    }
    s.lead = std::max(0, lead_frames);
    s.choke = std::max(0, choke_group);
    s.chokes = choke_group < 0 ? -choke_group : choke_group;
    core->voice_count = 0;  // drop active voices so none refers to the replaced data
}

void metronome_core_set_sound(MetronomeCore* core, int sound, const float* pcm, int count) {
    if (sound < 0 || sound >= METRONOME_SOUND_COUNT) return;
    metronome_core_set_slot(core, sound, pcm, count, 0, 0);
}

void metronome_core_start_pattern(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                                  int pattern_beats, const MetronomeStep* steps, int step_count) {
    if (core == nullptr) return;
    core->legacy = false;
    core->pattern_beats = std::max(1, pattern_beats);
    core->steps.clear();
    for (int i = 0; steps != nullptr && i < step_count; ++i) {
        const MetronomeStep& st = steps[i];
        if (st.beat < 0 || st.beat >= core->pattern_beats) continue;
        if (!(st.pos >= 0.0 && st.pos < 1.0)) continue;
        if (st.slot < 0 || st.slot >= METRONOME_MAX_SLOTS) continue;
        if (!(st.gain > 0.0f) || !std::isfinite(st.gain)) continue;
        core->steps.push_back(st);
    }
    core->Restart(bpm, beats_per_measure, beat_unit);
}

void metronome_core_start(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                          int accent_first_beat, const double* subdivision, int subdivision_count) {
    if (core == nullptr) return;
    // Convert to a step table: accent (beat 0 only, if enabled) or regular beat at the top of each beat,
    // subdivision sounds at the given positions in ascending order
    std::vector<double> subs;
    for (int i = 0; subdivision != nullptr && i < subdivision_count; ++i) {
        if (subdivision[i] > 0.0 && subdivision[i] < 1.0) subs.push_back(subdivision[i]);
    }
    std::sort(subs.begin(), subs.end());
    const int beats = std::max(1, beats_per_measure);
    std::vector<MetronomeStep> table;
    for (int b = 0; b < beats; ++b) {
        table.push_back({b, 0.0, (accent_first_beat != 0 && b == 0) ? METRONOME_SOUND_ACCENT : METRONOME_SOUND_CLICK, 1.0f});
        for (double p : subs) table.push_back({b, p, METRONOME_SOUND_SUB, 1.0f});
    }
    metronome_core_start_pattern(core, bpm, beats, beat_unit, beats, table.data(), static_cast<int>(table.size()));
    core->legacy = true;
}

void metronome_core_set_beat_limit(MetronomeCore* core, int beats) {
    if (core == nullptr) return;
    core->beat_limit = std::max(0, beats);
}

int metronome_core_finished(const MetronomeCore* core) { return core != nullptr && core->Finished() ? 1 : 0; }

int metronome_core_export_wav(const MetronomeCore* core, double seconds, const char* path) {
    if (core == nullptr || path == nullptr || !(seconds > 0.0) || seconds > 600.0) return -1;
    // Copy only the setup: slots, step table, meter and tempo. It does not change during playback, so reading
    // it alongside the audio thread is safe. Position state is not copied; the copy starts from beat 0.
    MetronomeCore copy;
    copy.sample_rate = core->sample_rate;
    for (int i = 0; i < METRONOME_MAX_SLOTS; ++i) copy.slots[i] = core->slots[i];
    copy.choke_frames = core->choke_frames;
    copy.pattern_beats = core->pattern_beats;
    copy.steps = core->steps;
    copy.legacy = core->legacy;
    copy.Restart(core->last_bpm, core->beats_per_measure, core->last_unit);

    const int frames = static_cast<int>(seconds * copy.sample_rate);
    std::vector<short> pcm(static_cast<size_t>(frames));
    for (int done = 0; done < frames;) {
        const int n = std::min(4096, frames - done);
        metronome_core_render_s16(&copy, pcm.data() + done, n, nullptr, nullptr, 0);
        done += n;
    }
    FILE* f = std::fopen(path, "wb");
    if (f == nullptr) return -1;
    auto u32 = [f](uint32_t v) { const unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)}; std::fwrite(b, 1, 4, f); };
    auto u16 = [f](uint16_t v) { const unsigned char b[2] = {(unsigned char)v, (unsigned char)(v >> 8)}; std::fwrite(b, 1, 2, f); };
    const uint32_t data_bytes = static_cast<uint32_t>(frames) * 2;
    std::fwrite("RIFF", 1, 4, f); u32(36 + data_bytes); std::fwrite("WAVEfmt ", 1, 8, f);
    u32(16); u16(1); u16(1); u32(static_cast<uint32_t>(copy.sample_rate)); u32(static_cast<uint32_t>(copy.sample_rate) * 2); u16(2); u16(16);
    std::fwrite("data", 1, 4, f); u32(data_bytes);
    for (short v : pcm) u16(static_cast<uint16_t>(v));   // little-endian
    const bool ok = std::ferror(f) == 0;
    std::fclose(f);
    return ok ? frames : -1;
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
