"""loox.py: frame builder and HackRF decoder for the Häfele Loox remote. See ../PROTOCOL.md.
SPDX-License-Identifier: GPL-3.0-or-later"""
import os
import subprocess

import numpy as np
from scipy import signal

SR = 8_000_000                    # HackRF sample rate
CARRIER_HZ = 2_450_016_200
TUNE_HZ = 2_452_000_000           # beside the signal, so it does not sit on the HackRF's DC spur
SPB = 640                         # samples per bit: 12.5 kbps
PREAMBLE = "01" * 16
CRC_MASK = [0x02203, 0x00006, 0x063ED, 0x0A01A, 0x02337, 0x0418E, 0x080DC, 0x02359, 0x00293,
            0x042E6, 0x0E22D, 0x08378, 0x02030, 0x00060, 0x06320, 0x0A261, 0x06320, 0x06320]


def checksum(ctr_cmd, offset=0):
    """18 checksum bits for the 20 bits counter + command (frame bits 84..103)"""
    v = sum(int(c) << i for i, c in enumerate(ctr_cmd))
    return "".join(str((bin(v & m).count("1") ^ (offset >> k)) & 1) for k, m in enumerate(CRC_MASK))


def frame(header, counter, command, offset=0):
    """122-bit frame as a string. header: 52 bits, command: 16 bits (frame bits 88..103)"""
    body = f"{counter:04b}" + command
    return PREAMBLE + header + body + checksum(body, offset)


def record(path, secs, lna=24, vga=20):
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    subprocess.run(["hackrf_transfer", "-r", path, "-f", str(TUNE_HZ), "-s", str(SR), "-a", "0",
                    "-l", str(lna), "-g", str(vga), "-n", str(int(SR * secs))], check=True,
                   stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def decode(path):
    """[(seconds, bits)] of every burst longer than 8 ms, in time order. Reads one second at a time."""
    raw = np.memmap(path, dtype=np.int8, mode="r")
    total, step, overlap = len(raw) // 2, SR, SR // 50          # 20 ms overlap: no burst is cut in half
    lowpass, out = signal.firwin(127, 1_200_000, fs=SR), []
    for a in range(0, total, step):
        blk = np.asarray(raw[2 * a:2 * min(total, a + step + overlap)], dtype=np.float32)
        x = (blk[0::2] + 1j * blk[1::2]) * np.exp(2j * np.pi * ((TUNE_HZ - CARRIER_HZ) / SR) * np.arange(len(blk) // 2))
        x = signal.lfilter(lowpass, 1, x)
        power = np.convolve(np.abs(x) ** 2, np.ones(64) / 64, "same")
        db = 10 * np.log10(power + 1e-9)
        lo, hi = np.percentile(db, 5), np.percentile(db, 99.5)
        if hi - lo < 8:
            continue                                            # nothing on air in this second
        edge = np.diff(np.concatenate(([0], (db > (lo + hi) / 2).astype(np.int8), [0])))
        freq = np.angle(x[1:] * np.conj(x[:-1]))
        for s, e in zip(np.where(edge == 1)[0], np.where(edge == -1)[0]):
            if (e - s) / SR < 0.008 or s >= step or e - s < 100 * SPB:
                continue
            seg = freq[s + 150:e - 150]
            seg = seg - (np.percentile(seg, 90) + np.percentile(seg, 10)) / 2
            n = len(seg) // SPB
            phase = max(range(0, SPB, 10), key=lambda p: np.abs(seg[p:p + n * SPB:SPB]).mean())
            out.append(((a + s) / SR, "".join("1" if v > 0 else "0" for v in seg[phase::SPB])))
    return out


def align(bits):
    """The 122-bit frame inside a decoded burst, or None. The burst may start or end a bit or two off."""
    for shift in range(0, 4):
        f = bits[shift:shift + 122]
        if len(f) == 122 and f.startswith(PREAMBLE):
            return f
    f = "0" + bits                                              # first bit lost at the start of the burst
    return f[:122] if len(f) >= 122 and f.startswith(PREAMBLE) else None
