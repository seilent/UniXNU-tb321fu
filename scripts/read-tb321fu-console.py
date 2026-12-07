#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
import argparse
import os
import select
import signal
import sys
import termios
import time
from datetime import datetime
from pathlib import Path

VID, PID, SERIAL = '1209', '0001', 'TB321FUXNU1'


def wall():
    return datetime.now().strftime('%Y-%m-%d %H:%M:%S.%f')[:-3]


def find():
    for tty in sorted(Path('/sys/class/tty').glob('ttyACM*')):
        device = (tty / 'device').resolve()
        for parent in (device, *device.parents):
            if (parent / 'idVendor').is_file():
                ids = [(parent / name).read_text().strip() if (parent / name).is_file() else ''
                       for name in ('idVendor', 'idProduct', 'serial')]
                if ids == [VID, PID, SERIAL]:
                    try:
                        major, minor = (tty / 'dev').read_text().strip().split(':')
                    except OSError:
                        break
                    return Path('/dev') / tty.name, parent.name, os.makedev(int(major), int(minor))
                break
    return None


def raw(fd):
    attrs = termios.tcgetattr(fd)
    attrs[0] = 0
    attrs[1] = 0
    attrs[2] = termios.CS8 | termios.CREAD | termios.HUPCL | termios.CLOCAL
    attrs[3] = 0
    attrs[4] = termios.B9600
    attrs[5] = termios.B9600
    attrs[6][termios.VMIN] = 0
    attrs[6][termios.VTIME] = 0
    termios.tcsetattr(fd, termios.TCSANOW, attrs)
    termios.tcflush(fd, termios.TCOFLUSH)


class Capture:
    def __init__(self, out):
        out.mkdir(parents=True, exist_ok=True)
        self.events = open(out / 'capture.log', 'a', buffering=1)
        self.lines = open(out / 'console.log', 'a', buffering=1)
        self.raw = open(out / 'console.raw', 'ab', buffering=0)
        self.partial = b''
        self.first = None
        self.bytes = 0
        self.count = 0

    def event(self, text):
        self.events.write(f'{wall()} {text}\n')

    def feed(self, data):
        if self.first is None:
            self.first = time.monotonic()
        self.raw.write(data)
        self.bytes += len(data)
        self.partial += data
        *complete, self.partial = self.partial.split(b'\n')
        for line in complete:
            self.line(line)

    def line(self, data):
        offset = time.monotonic() - self.first
        text = data.rstrip(b'\r').decode('utf-8', 'replace')
        self.lines.write(f'{wall()} +{offset:.3f} {text}\n')
        self.count += 1

    def flush(self):
        if self.partial:
            self.line(self.partial)
            self.partial = b''


def main():
    parser = argparse.ArgumentParser(prog='read-tb321fu-console.py',
                                     description='Read the TB321FU kernel console from its USB serial port.')
    parser.add_argument('--out', required=True, type=Path, help='the round record directory')
    parser.add_argument('--seconds', type=int, default=900, help='the whole capture, waiting included')
    parser.add_argument('--gone', type=int, default=60,
                        help='end this long after the port went away, once it was seen')
    args = parser.parse_args()
    capture = Capture(args.out)
    stop = []
    signal.signal(signal.SIGTERM, lambda *_: stop.append('SIGTERM'))
    signal.signal(signal.SIGINT, lambda *_: stop.append('SIGINT'))
    start = time.monotonic()
    end = start + args.seconds
    capture.event(f'waiting for {VID}:{PID} serial {SERIAL}, read only, for {args.seconds} s')
    seen, opened, gone_at, said, refused = False, False, None, start, None
    while not stop and time.monotonic() < end:
        if gone_at is not None and time.monotonic() - gone_at >= args.gone:
            capture.event(f'the port has been gone for {args.gone} s')
            break
        found = find()
        if found is None:
            if time.monotonic() - said >= 10:
                state = 'gone' if seen else 'absent'
                capture.event(f'{state}: no {VID}:{PID} serial {SERIAL} after {time.monotonic() - start:.0f} s')
                said = time.monotonic()
            time.sleep(0.2)
            continue
        node, usb, rdev = found
        seen = True
        try:
            fd = os.open(node, os.O_RDONLY | os.O_NOCTTY | os.O_NONBLOCK)
        except OSError as error:
            if refused is None or time.monotonic() - refused >= 10:
                capture.event(f'present {node} (usb {usb}), not opened: {error.strerror}')
                refused = time.monotonic()
            time.sleep(1)
            continue
        if os.fstat(fd).st_rdev != rdev:
            os.close(fd)
            if refused is None or time.monotonic() - refused >= 10:
                capture.event(f'{node} is no longer the port of usb {usb}, closed')
                refused = time.monotonic()
            time.sleep(0.2)
            continue
        try:
            raw(fd)
        except termios.error as error:
            os.close(fd)
            capture.event(f'present {node} (usb {usb}), raw mode refused: {error.args[-1]}')
            time.sleep(1)
            continue
        opened, gone_at = True, None
        capture.event(f'present {node} (usb {usb}), opened read only at {time.monotonic() - start:.1f} s')
        before = capture.bytes
        while not stop and time.monotonic() < end:
            ready, _, _ = select.select([fd], [], [], 0.5)
            if not ready:
                continue
            try:
                data = os.read(fd, 65536)
            except BlockingIOError:
                continue
            except OSError as error:
                capture.event(f'{node} read: {error.strerror}')
                break
            if not data:
                capture.event(f'{node} closed by the host')
                break
            capture.feed(data)
        os.close(fd)
        capture.flush()
        capture.event(f'{node} done, {capture.bytes - before} bytes in this connection')
        gone_at = time.monotonic()
        said = gone_at
    capture.flush()
    reason = stop[0] if stop else 'the time limit' if time.monotonic() >= end else 'the port went away'
    state = 'port opened' if opened else 'port seen, never opened' if seen else 'port never seen'
    capture.event(f'end on {reason}: {capture.bytes} bytes, {capture.count} lines, {state}')
    if not seen:
        sys.exit(2)
    if not opened:
        sys.exit(4)
    if capture.bytes == 0:
        sys.exit(3)


if __name__ == '__main__':
    main()
