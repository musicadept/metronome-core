#!/usr/bin/env python3
# Copyright 2026 MusicAdept
# SPDX-License-Identifier: Apache-2.0
"""Fails if the C++ example in README.md differs from main.cpp (apart from the license lines)."""
import pathlib
import re
import sys

here = pathlib.Path(__file__).resolve().parent
source = (here / 'main.cpp').read_text(encoding='utf-8')
code = '\n'.join(line for line in source.split('\n') if not line.startswith('// ')).strip()
blocks = re.findall(r'```cpp\n(.*?)```', (here / '../../README.md').read_text(encoding='utf-8'), re.S)
if [b.strip() for b in blocks] != [code]:
    sys.exit('README.md: the C++ example is not the same as examples/render_wav/main.cpp')
print('README.md example matches main.cpp')
