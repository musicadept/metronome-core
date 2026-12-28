# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
#
# python rec.py <out.wav> <seconds>  Records the default input as mono 44100 Hz 24-bit WAV and logs overflows and gaps
# Prints "ready" once sound arrives, and the statistics at the end. Exit status 0 only for a complete recording; on an
# error or a signal the file is closed properly and holds what was recorded until then.
import sys, queue, signal, threading, time, wave, json
import numpy as np, sounddevice as sd
out, secs = sys.argv[1], float(sys.argv[2])
SR = 44100
SILENCE_LIMIT = 10  # give up if there is nothing but zeros for so many seconds at the start
q = queue.Queue(); stats = {'frames': 0, 'callbacks': 0, 'status_flags': [], 'adc_gaps': 0}
last = [None]
heard = threading.Event()
def on_signal(number, _):
    for s in (signal.SIGINT, signal.SIGTERM): signal.signal(s, signal.SIG_IGN)  # a second one must not interrupt the cleanup
    print('stopped by signal', number, file=sys.stderr); sys.exit(128 + number)
for s in (signal.SIGINT, signal.SIGTERM): signal.signal(s, on_signal)  # SIGINT is ignored by default in a background process
def cb(indata, frames, t, status):
    stats['callbacks'] += 1
    if status: stats['status_flags'].append([stats['frames'], str(status)])
    # check continuity with the ADC time reported by PortAudio
    if last[0] is not None and t.inputBufferAdcTime > 0:
        exp = last[0][0] + last[0][1] / SR
        if abs(t.inputBufferAdcTime - exp) > 0.002: stats['adc_gaps'] += 1
    last[0] = (t.inputBufferAdcTime, frames)
    stats['frames'] += frames
    if not heard.is_set() and indata.any(): heard.set()
    q.put(indata[:, 0].copy())
done = threading.Event()
write_error = []
def writer(w):
    try:
        while not (done.is_set() and q.empty()):
            try: x = q.get(timeout=0.2)
            except queue.Empty: continue
            v = np.clip(np.round(x.astype(np.float64) * 8388607), -8388608, 8388607).astype('<i4')
            w.writeframes(v.view(np.uint8).reshape(-1, 4)[:, :3].tobytes())
    except Exception as e: write_error.append(e)
with wave.open(out, 'wb') as w:
    w.setnchannels(1); w.setsampwidth(3); w.setframerate(SR)
    th = threading.Thread(target=writer, args=(w,), daemon=True); th.start()
    try:
        t0 = time.time()
        with sd.InputStream(samplerate=SR, channels=1, dtype='float32', callback=cb, latency='high'):
            if not heard.wait(SILENCE_LIMIT):
                sys.exit(f'no sound from the microphone within {SILENCE_LIMIT} seconds: is this program allowed to use it?')
            print('ready', flush=True)
            t0 = time.time()
            while time.time() - t0 < secs and not write_error: time.sleep(0.2)
    finally:
        done.set(); th.join()
if write_error: sys.exit(f'cannot write {out}: {write_error[0]}')
stats['wall_seconds'] = time.time() - t0; stats['recorded_seconds'] = stats['frames'] / SR
stats['status_flags'] = stats['status_flags'][:50]
print(json.dumps(stats)); open(out + '.stats.json', 'w').write(json.dumps(stats))
