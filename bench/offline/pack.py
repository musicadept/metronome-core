#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Packs the frame lists of a full run into one archive and writes the checksums.

Usage: python3 pack.py <run directory printed by run.sh> <archive.tar.xz> <SHA256SUMS>

The archive holds native-8h/, wasm-8h/ and native-24h/ with <rate>_<bpm>_<subdivision>.{beats,clicks}.i64
(little-endian int64 frame numbers), SHA256SUMS and a short README. Owner, time and permissions are fixed, so the
archive says nothing about the machine that made it.
"""
import hashlib
import io
import os
import sys
import tarfile

README = """Beat positions of the MusicAdept metronome core

native-8h/   60 setups, 8 hours each, native build
wasm-8h/     the same 60 setups, WebAssembly build
native-24h/  3 setups, 24 hours each, native build

<sample rate>_<bpm>_<subdivision>.beats.i64   start frame of every beat
<sample rate>_<bpm>_<subdivision>.clicks.i64  start frame of every click, subdivisions included

Each file is a list of little-endian 64-bit integers: frame numbers counted from the start.
Beat k is ideally at k * sample rate * 60 / bpm. Check the files with SHA256SUMS.

License: CC BY 4.0, https://creativecommons.org/licenses/by/4.0/
Credit: MusicAdept, https://www.musicadept.com/
"""


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    out, archive, sums_path = sys.argv[1:]
    raw = os.path.join(out, 'raw')
    names = [f'{d}/{f}' for d in ('native-8h', 'wasm-8h', 'native-24h') for f in sorted(os.listdir(os.path.join(raw, d)))]
    if len(names) != 246:
        sys.exit(f'{len(names)} files, expected 246: run bench/offline/run.sh with HOURS=8 first')
    data = {n: open(os.path.join(raw, n), 'rb').read() for n in names}
    sums = ''.join(f'{hashlib.sha256(data[n]).hexdigest()}  {n}\n' for n in names)
    with tarfile.open(archive, 'w:xz', format=tarfile.USTAR_FORMAT, preset=9) as t:
        for name, body in [('README.txt', README.encode()), ('SHA256SUMS', sums.encode())] + [(n, data[n]) for n in names]:
            info = tarfile.TarInfo(f'metronome-core-beat-frames/{name}')
            info.size, info.mode, info.mtime = len(body), 0o644, 0
            t.addfile(info, io.BytesIO(body))
    with open(sums_path, 'w', encoding='utf-8') as f:
        f.write(sums)
    print(f'{hashlib.sha256(open(archive, "rb").read()).hexdigest()}  {os.path.basename(archive)}')


if __name__ == '__main__':
    main()
