#!/usr/bin/env python3
"""find_remote_id.py: record your own Loox remote with a HackRF and print the two lines for config.h.
SPDX-License-Identifier: GPL-3.0-or-later

    ./find_remote_id.py                    record 10 s while you tap the buttons, then decode
    ./find_remote_id.py recording.cs8      decode an existing recording (8 Msps, tuned to 2452 MHz)

Hold the remote about half a metre from the antenna. Needs numpy, scipy and hackrf_transfer.
"""
import os
import sys
import tempfile
from collections import Counter

import loox


def analyse(path):
    frames = [f for f in (loox.align(b) for _, b in loox.decode(path)) if f]
    print(f"{len(frames)} frames decoded")
    if len(frames) < 10:
        sys.exit("Too few. Hold the remote closer to the antenna and keep tapping during the recording.")
    header, n = Counter(f[32:84] for f in frames).most_common(1)[0]
    if n < 0.6 * len(frames):
        sys.exit("The frames do not agree on one remote ID. Is another remote in use, or the signal weak?")
    frames = [f for f in frames if f[32:84] == header]
    # What the known checksum rule leaves over must be the same in every frame: that is the offset
    left = Counter()
    for f in frames:
        rule = loox.checksum(f[84:104])
        left[sum((int(a) ^ int(b)) << k for k, (a, b) in enumerate(zip(f[104:], rule)))] += 1
    offset, ok = left.most_common(1)[0]
    commands = Counter(f[88:104] for f in frames)
    print(f"remote ID agreed in {n} frames, checksum rule fits {ok} of {n}, {len(commands)} different commands")
    if ok < 0.6 * n or len(commands) < 2:
        print("WARNING: not convincing. Record again and tap at least two different buttons.")
    print("\nPut these lines in firmware/loox_tx/config.h and keep them private:\n")
    print(f'#define LOOX_DEVICE_HDR "{header}"')
    print(f"#define LOOX_CRC_OFFSET 0x{offset:05X}")


if __name__ == "__main__":
    if len(sys.argv) > 1:
        analyse(sys.argv[1])
    else:
        with tempfile.TemporaryDirectory() as d:                # 160 MB, removed afterwards
            p = os.path.join(d, "remote.cs8")
            print("Recording 10 s: tap buttons 1, 2 and the power button, about twice a second...")
            loox.record(p, 10)
            analyse(p)
