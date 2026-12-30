#!/usr/bin/env python3
"""term.py: serial terminal for the Loox transmitter. Needs pyserial.

Use this instead of `screen`. `screen` asserts DTR when it opens the port, and on this
ESP32-S3's native USB the DTR/RTS lines are boot straps — asserting them can drop the board
into ROM download mode, where it goes silent and needs a BOOT+RESET to recover. This opens
the port with both lines held low, which is safe.

    ./term.py                       # connect, type commands, Ctrl-C to quit
    ./term.py --port /dev/cu.usbmodemXXXX
    ./term.py -c on                 # send one command and exit
"""
import argparse
import glob
import sys
import threading
import time

import serial


def find_port():
    cands = sorted(glob.glob("/dev/cu.usbmodem*") + glob.glob("/dev/ttyACM*"))
    if len(cands) != 1:
        sys.exit(f"found {len(cands)} USB serial ports, choose one with --port: {' '.join(cands)}")
    return cands[0]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", default=None)
    ap.add_argument("-c", "--command", help="send one command, print the reply, exit")
    args = ap.parse_args()
    port = args.port or find_port()

    s = serial.Serial()
    s.port = port
    s.baudrate = 115200
    s.timeout = 0.2
    s.dtr = False          # never assert these on a native-USB S3
    s.rts = False
    try:
        s.open()
    except Exception as e:
        sys.exit(f"cannot open {port}: {e}")

    if args.command:
        time.sleep(0.3)
        s.reset_input_buffer()
        s.write((args.command + "\n").encode())
        deadline = time.time() + 6
        while time.time() < deadline:
            sys.stdout.write(s.read(256).decode(errors="replace"))
            sys.stdout.flush()
        s.close()
        return

    print(f"connected to {port} — type a command, Ctrl-C to quit")
    print("try: help")

    stop = threading.Event()

    def reader():
        while not stop.is_set():
            try:
                d = s.read(256)
            except Exception:
                break
            if d:
                sys.stdout.write(d.decode(errors="replace"))
                sys.stdout.flush()

    t = threading.Thread(target=reader, daemon=True)
    t.start()
    s.write(b"\n")
    try:
        for line in sys.stdin:
            s.write(line.encode())
    except KeyboardInterrupt:
        pass
    finally:
        stop.set()
        time.sleep(0.3)
        s.close()
        print("\ndisconnected")


if __name__ == "__main__":
    main()
