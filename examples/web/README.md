# Browser example

A small page that runs the engine inside an AudioWorklet. Plain files, no bundler
and no dependencies.

```sh
wasm/build.sh                          # once; needs Emscripten, writes wasm/metronome.wasm
python3 -m http.server 8000 --bind 127.0.0.1    # in the root of the repository
```

Then open <http://127.0.0.1:8000/examples/web/>.

- **HTTPS or localhost.** Browsers offer AudioWorklet only in secure contexts. Opening
  the file directly (`file://`), or over plain HTTP from another machine, does not work.
- **Tempo counts quarter notes.** At 120 BPM a beat in 4/4 lasts 0.5 s; in 6/8 each
  counted beat is an eighth note and lasts 0.25 s.
- **Sound starts only after a click.** Browsers do not let a page play audio before that.

| File | What it does |
|---|---|
| `worklet.js` | the audio thread: instantiates the `.wasm`, renders 128 frames at a time, reports the frame of every beat |
| `metronome-audio.mjs` | loads the files, creates the nodes, raises the loudness, sends start and stop |
| `metronome-web.mjs` | step tables, WAV reading, resampling |
| `main.js`, `index.html` | the page |
| `slow-load.test.mjs` | regression test in a headless Chromium: settings changed while the files are still loading |

`worklet.js` contains the same code as the audio thread of the
[online metronome](https://www.musicadept.com/en/tools/metronome/); only the comments
differ. The page around it is much simpler than the one on the site.

What to keep if you copy it: changing tempo or stopping fades out over 6 ms first, so
there is no click. Messages are handled between two `process()` calls, so sounds and
rhythm never change while the core is rendering. The beat lights follow the frame
numbers sent by the audio thread and use no timer of their own.
