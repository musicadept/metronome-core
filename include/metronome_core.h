// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// Metronome rendering core, C interface. See src/metronome_core.cpp for how it works.
//
// The core decides what sounds in a given stretch of audio and how it is mixed: it lays out beats from
// tempo and meter, triggers sounds at positions listed in a step table, and sums everything that is
// ringing. Tails run on into the next beat instead of being cut at the beat boundary. The host only
// passes the rendered samples to its audio output and uses the beat events to drive the UI.
//
// There are two ways to set up a rhythm:
//   - set_sound / start: three sounds (accent, beat, subdivision) plus subdivision positions.
//   - set_slot / start_pattern: up to 16 sound slots and a step table (beat, position, slot, gain).
//     Several sounds may share a position. A slot can have a lead time (for spoken counts, so the vowel
//     lands on the beat) and a choke group (a new sound fades out older ones in the group).
//
// Threading: call set_sound / set_slot / start / start_pattern only while nothing is rendering (stop,
// change, restart). The render functions are meant to be called from the audio thread.
#ifndef METRONOME_CORE_H
#define METRONOME_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MetronomeCore MetronomeCore;

enum {
    METRONOME_SOUND_ACCENT = 0,  // accented first beat (slot 0 in the slot interface)
    METRONOME_SOUND_CLICK = 1,   // regular beat
    METRONOME_SOUND_SUB = 2,     // subdivision (the simple interface falls back to CLICK if not loaded)
    METRONOME_SOUND_COUNT = 3,
    METRONOME_MAX_SLOTS = 16,    // number of sound slots
};

MetronomeCore* metronome_core_create(int sample_rate);
void metronome_core_destroy(MetronomeCore* core);

// ---- Simple interface ----

// Loads one sound: mono float in [-1, 1] at the sample rate given to create. The data is copied;
// count <= 0 clears the sound.
void metronome_core_set_sound(MetronomeCore* core, int sound, const float* pcm, int count);

// Sets the rhythm and restarts from the top of beat 0, dropping any tails still ringing.
//   bpm: quarter notes per minute; one beat lasts 60 / bpm * 4 / beat_unit seconds
//   subdivision: positions within the beat as a fraction of it (0 < p < 1); may be NULL
void metronome_core_start(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                          int accent_first_beat, const double* subdivision, int subdivision_count);

// ---- Slots and step table ----

// Loads one slot (0 <= slot < METRONOME_MAX_SLOTS). The data is copied; count <= 0 clears the slot.
//   lead_frames: how many frames before its position the sound starts playing (e.g. the consonant of a
//                spoken count); >= 0
//   choke_group: 0 = none. > 0 = member of that group: when a member sounds, older members still ringing
//                fade out over 30 ms. < 0 = one-way: fades out the members of group -choke_group but does
//                not belong to it, so it is never choked (a closed hi-hat cuts an open one, but closed
//                hits do not cut each other). With a lead time, the fade begins at the step position,
//                not when the sound starts.
// Limit: a lead time should be shorter than the time since the previous step that chokes the same group. With
// a longer one the new sound is already playing when that step arrives, counts as older, and is faded out
// from then on. Step spacing shrinks as the tempo rises, so check the fastest tempo you allow.
void metronome_core_set_slot(MetronomeCore* core, int slot, const float* pcm, int count,
                             int lead_frames, int choke_group);

typedef struct {
    int beat;     // beat in the step table (0-based, < pattern_beats)
    double pos;   // position within the beat, as a fraction (0 <= pos < 1); see the note on rounding below
    int slot;     // slot to play
    float gain;   // linear gain
} MetronomeStep;

// Starts from the top of beat 0 using a step table, dropping any tails. pattern_beats >= 1 and may differ
// from beats_per_measure (e.g. a two-bar groove); beat_indices in beat events still wrap at
// beats_per_measure. Invalid steps are ignored.
// Rounding: a position is rounded to the nearest frame. If pos is so close to 1 that it rounds to the end of
// the beat (within half a frame of the next beat, e.g. 0.99999 at 120 BPM and 44100 Hz), a step without a lead
// time does not sound at all, and one with a lead time lands on the next beat. The subdivision positions of
// metronome_core_start round the same way.
void metronome_core_start_pattern(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                                  int pattern_beats, const MetronomeStep* steps, int step_count);

// Preview: call after starting. Only the first `beats` beats trigger sounds (the lead of beat `beats` does
// not reach back into the last one); after that only tails play. 0 = no limit. Every start resets it.
void metronome_core_set_beat_limit(MetronomeCore* core, int beats);

// Returns 1 once a beat limit is set, that many beats have played and all tails have ended.
int metronome_core_finished(const MetronomeCore* core);

// Renders `seconds` seconds (up to 600) of the current setup (slots, step table, meter, tempo) offline
// from the top of beat 0 and writes a 16-bit mono WAV. It renders on a copy through the same mixing, choke
// and limiter path as playback, so it may run on any thread during playback, but not while the setup is
// being changed. Returns the number of frames written, or -1 on failure.
int metronome_core_export_wav(const MetronomeCore* core, double seconds, const char* path);

// If steps on beat 0 have a lead time, playback opens with a lead-in as long as the largest lead, and
// beat 0 falls right after it. next_beat_frames then returns the lead-in length first. Without lead times
// there is no lead-in.

// ---- Rendering ----

// Length in frames of the beat about to start. Call it on a beat boundary (for hosts that render one beat
// at a time); in the middle of a beat it returns the frames left in that beat.
int metronome_core_next_beat_frames(const MetronomeCore* core);

// Renders count frames. Each beat that starts within them is reported as an event: beat_offsets[i] is its
// frame offset in this output, beat_indices[i] its 0-based index in the measure. Pass both event arrays or
// NULL for both: if only one is given, nothing is written to it. Returns the number of events, capped at
// max_events, with or without the arrays.
int metronome_core_render(MetronomeCore* core, float* out, int count,
                          int* beat_offsets, int* beat_indices, int max_events);

// Same, with 16-bit integer output.
int metronome_core_render_s16(MetronomeCore* core, short* out, int count,
                              int* beat_offsets, int* beat_indices, int max_events);

#ifdef __cplusplus
}
#endif

#endif  // METRONOME_CORE_H
