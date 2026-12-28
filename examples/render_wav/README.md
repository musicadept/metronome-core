# render_wav

The shortest useful program: ten seconds of clicks at 120 BPM, written to
`click.wav` (44.1 kHz, 16-bit, mono, 441,000 frames, 20 clicks). It makes its own
click sound, so it needs no other files.

```sh
cmake -B build && cmake --build build
./build/render_wav        # Visual Studio: build\Debug\render_wav.exe
```

Without CMake, from the root of the repository:

```sh
c++ -std=c++17 -O2 -Iinclude examples/render_wav/main.cpp src/metronome_core.cpp -o render_wav
./render_wav
```

The code in the main README is this file. `check_readme.py` checks that they stay
the same.
