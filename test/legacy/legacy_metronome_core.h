// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// C interface of the earlier version of the metronome core, kept as the reference for the regression tests.
//
// The core decides what sounds in a given stretch of audio and how it is mixed: it lays out the start of each
// sound from tempo, meter, accent and subdivision, and sums everything that is ringing (tails may run into
// the next beat). The host passes the samples to its audio output and drives its UI from the beat events.
//
// Threading: call set_sound / start only while nothing is rendering; the render functions belong to the audio thread.
#ifndef METRONOME_CORE_H
#define METRONOME_CORE_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct MetronomeCore MetronomeCore;

enum {
    METRONOME_SOUND_ACCENT = 0,  // accented first beat
    METRONOME_SOUND_CLICK = 1,   // regular beat
    METRONOME_SOUND_SUB = 2,     // subdivision (falls back to the regular beat if not loaded)
    METRONOME_SOUND_COUNT = 3,
};

MetronomeCore* metronome_core_create(int sample_rate);
void metronome_core_destroy(MetronomeCore* core);

// Loads one sound: mono float in [-1, 1] at the sample rate given to create. Copied; count <= 0 clears it.
void metronome_core_set_sound(MetronomeCore* core, int sound, const float* pcm, int count);

// Sets the rhythm and restarts from the top of beat 0 (drops any tails still ringing).
//   bpm: quarter notes per minute; one beat lasts 60 / bpm * 4 / beat_unit seconds
//   subdivision: positions within the beat as a fraction of it (0 < p < 1); may be NULL
void metronome_core_start(MetronomeCore* core, double bpm, int beats_per_measure, int beat_unit,
                          int accent_first_beat, const double* subdivision, int subdivision_count);

// Length in frames of the next beat. Only meaningful on a beat boundary (for hosts that render per beat).
int metronome_core_next_beat_frames(const MetronomeCore* core);

// Renders count frames. Each beat start is reported as an event: beat_offsets[i] is its frame in this output,
// beat_indices[i] its 0-based index in the measure. The arrays may be NULL. Returns the number of events (at most max_events are written).
int metronome_core_render(MetronomeCore* core, float* out, int count,
                          int* beat_offsets, int* beat_indices, int max_events);

// Same, with 16-bit integer output.
int metronome_core_render_s16(MetronomeCore* core, short* out, int count,
                              int* beat_offsets, int* beat_indices, int max_events);

#ifdef __cplusplus
}
#endif

#endif  // METRONOME_CORE_H
