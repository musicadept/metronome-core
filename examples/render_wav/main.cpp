// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
#include "metronome_core.h"
#include <cmath>

int main() {
    auto* m = metronome_core_create(44100);
    float tick[441];
    for (int i = 0; i < 441; ++i)
        tick[i] = 0.5f * std::sin(0.25f * i) * (1.0f - i / 441.0f);
    metronome_core_set_sound(m, METRONOME_SOUND_CLICK, tick, 441);
    metronome_core_start(m, 120.0, 4, 4, 0, nullptr, 0);
    const int n = metronome_core_export_wav(m, 10.0, "click.wav");
    metronome_core_destroy(m);
    return n == 441000 ? 0 : 1;
}
