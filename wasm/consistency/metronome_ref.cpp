// Copyright 2026 MusicAdept
// SPDX-License-Identifier: Apache-2.0
//
// The native side of the consistency test: renders the given setup with the natively compiled metronome core
// (source files unchanged) and writes samples and beats as the reference. Compiled and called by gen-metronome-ref.mjs.
//
//   metronome_ref <spec file> <out samples.f32> <out beats.txt>
//
// Spec file (text, one item per line):
//   rate <sample rate>
//   slot <slot> <file with raw little-endian mono float32 samples; the rest of the line, spaces allowed>
//   legacy <bpm> <beats per measure> <beat unit> <accent first beat 0/1> <number of subdivisions> <position>...
//   pattern <bpm> <beats per measure> <beat unit> <step table length in beats> <number of steps>, followed by one line per step: step <beat> <position> <slot> <gain>
//   frames <total frames>
//   chunk <frames per render call>     (deliberately not the browser's 128: the result must not depend on it)
// Beats output: one "frame index-in-measure" per line, frames counted from the start of rendering.
#include "metronome_core.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

static std::vector<float> ReadF32(const std::string& path) {
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f) { std::fprintf(stderr, "cannot read %s\n", path.c_str()); std::exit(2); }
    const std::streamsize bytes = f.tellg();
    f.seekg(0);
    std::vector<float> v(static_cast<size_t>(bytes) / sizeof(float));
    f.read(reinterpret_cast<char*>(v.data()), static_cast<std::streamsize>(v.size() * sizeof(float)));
    return v;
}

int main(int argc, char** argv) {
    if (argc != 4) { std::fprintf(stderr, "usage: metronome_ref <spec> <out.f32> <out-events.txt>\n"); return 2; }
    std::ifstream spec(argv[1]);
    if (!spec) { std::fprintf(stderr, "cannot read %s\n", argv[1]); return 2; }

    int rate = 44100, frames = 0, chunk = 4096;
    std::vector<std::pair<int, std::vector<float>>> slots;
    bool legacy = false, have_start = false;
    double bpm = 120;
    int beats = 4, unit = 4, accent = 1, pattern_beats = 4;
    std::vector<double> subs;
    std::vector<MetronomeStep> steps;

    auto num = [](const std::string& s) { return std::strtod(s.c_str(), nullptr); };
    std::string line;
    while (std::getline(spec, line)) {
        std::istringstream in(line);
        std::string key;
        if (!(in >> key)) continue;
        if (key == "slot") {  // the path is the rest of the line and may contain spaces
            int slot = 0;
            std::string path;
            if (!(in >> slot) || !std::getline(in >> std::ws, path)) { std::fprintf(stderr, "bad slot line\n"); return 2; }
            slots.emplace_back(slot, ReadF32(path));
            continue;
        }
        std::vector<std::string> a;
        for (std::string t; in >> t;) a.push_back(t);
        if (key == "rate") rate = std::atoi(a.at(0).c_str());
        else if (key == "frames") frames = std::atoi(a.at(0).c_str());
        else if (key == "chunk") chunk = std::atoi(a.at(0).c_str());
        else if (key == "legacy") {
            legacy = have_start = true;
            bpm = num(a.at(0)); beats = std::atoi(a.at(1).c_str()); unit = std::atoi(a.at(2).c_str()); accent = std::atoi(a.at(3).c_str());
            const int n = std::atoi(a.at(4).c_str());
            for (int i = 0; i < n; ++i) subs.push_back(num(a.at(5 + static_cast<size_t>(i))));
        } else if (key == "pattern") {
            have_start = true;
            bpm = num(a.at(0)); beats = std::atoi(a.at(1).c_str()); unit = std::atoi(a.at(2).c_str()); pattern_beats = std::atoi(a.at(3).c_str());
        } else if (key == "step") {
            steps.push_back({std::atoi(a.at(0).c_str()), num(a.at(1)), std::atoi(a.at(2).c_str()), static_cast<float>(num(a.at(3)))});
        } else { std::fprintf(stderr, "unknown key %s\n", key.c_str()); return 2; }
    }
    if (!have_start || frames <= 0 || chunk <= 0) { std::fprintf(stderr, "bad spec\n"); return 2; }

    MetronomeCore* core = metronome_core_create(rate);
    for (const auto& s : slots) metronome_core_set_slot(core, s.first, s.second.data(), static_cast<int>(s.second.size()), 0, 0);
    if (legacy) {
        metronome_core_start(core, bpm, beats, unit, accent, subs.data(), static_cast<int>(subs.size()));
    } else {
        metronome_core_start_pattern(core, bpm, beats, unit, pattern_beats, steps.data(), static_cast<int>(steps.size()));
    }

    std::vector<float> out(static_cast<size_t>(frames));
    std::FILE* ev = std::fopen(argv[3], "w");
    if (ev == nullptr) return 2;
    int offsets[64], indices[64];
    for (int done = 0; done < frames;) {
        const int n = std::min(chunk, frames - done);
        const int k = metronome_core_render(core, out.data() + done, n, offsets, indices, 64);
        for (int i = 0; i < k; ++i) std::fprintf(ev, "%d %d\n", done + offsets[i], indices[i]);
        done += n;
    }
    std::fclose(ev);
    metronome_core_destroy(core);

    std::FILE* f = std::fopen(argv[2], "wb");
    if (f == nullptr) return 2;
    std::fwrite(out.data(), sizeof(float), out.size(), f);
    std::fclose(f);
    return 0;
}
