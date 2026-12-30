#!/usr/bin/env python3
"""test_loox.py: check the decoder on a synthetic recording with a made-up remote. No hardware needed."""
import io
import os
import random
import tempfile
from contextlib import redirect_stdout

import numpy as np

import find_remote_id
import loox

random.seed(1)
rng = np.random.default_rng(1)
header, offset = "".join(random.choice("01") for _ in range(52)), 0x15A3C
commands = ["0010000000100000", "0001000000000000", "0100000001111111", "0100000000000000"]
n = int(loox.SR * 1.5)
iq = rng.normal(0, 3, n) + 1j * rng.normal(0, 3, n)
sent = []
for i in range(60):
    bits = loox.frame(header, i // 4 % 16, commands[i // 15], offset)
    sent.append(bits)
    f = np.repeat(np.where(np.array(list(bits)) == "1", 187_500.0, -187_500.0), loox.SPB) + 9_000   # 9 kHz off
    at = int((0.05 + i * 0.02) * loox.SR)
    phase = 2 * np.pi * np.cumsum(f + loox.CARRIER_HZ - loox.TUNE_HZ) / loox.SR
    iq[at:at + len(f)] += 40 * np.exp(1j * phase)
raw = np.empty(2 * n, dtype=np.int8)
raw[0::2], raw[1::2] = np.clip(iq.real, -127, 127), np.clip(iq.imag, -127, 127)

with tempfile.TemporaryDirectory() as d:
    p = os.path.join(d, "t.cs8")
    raw.tofile(p)
    got = [loox.align(b) for _, b in loox.decode(p)]
    out = io.StringIO()
    with redirect_stdout(out):
        find_remote_id.analyse(p)
assert got == sent, f"{sum(a == b for a, b in zip(got, sent))} of {len(sent)} frames correct, {len(got)} decoded"
assert f'"{header}"' in out.getvalue() and f"0x{offset:05X}" in out.getvalue(), out.getvalue()
print(f"OK: {len(sent)} frames decoded without errors, remote ID and checksum offset found")
