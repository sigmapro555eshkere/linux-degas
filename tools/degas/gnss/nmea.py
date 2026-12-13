#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Receive NMEA from the HyperOS 3 MediaTek GNSS daemon."""

import argparse
import contextlib
import re
import select
import signal
import socket
import struct
import sys
import time

# The stock HAL passes the full sun_path to bind() and sendto().
HAL_TO_MNL = b"\0mtk_hal2mnl".ljust(108, b"\0")
MNL_TO_HAL = b"\0mtk_mnl2hal".ljust(108, b"\0")
HAL_INIT = struct.pack("<II", 1, 101)
HAL_START = struct.pack("<IIf", 1, 102, 1.4)
HAL_STOP = struct.pack("<II", 1, 103)
# mnl2hal_gps_status sends a length-prefixed Android GpsStatusValue.
ENGINE_OFF = struct.pack("<IIII", 1, 102, 4, 4)
NMEA_HEADER = (1, 104)
NMEA_PATTERN = re.compile(rb"\$([A-Z]{5},[ -~]+)\*([0-9A-Fa-f]{2})")


def nmea_sentence(packet):
    if len(packet) < 21 or struct.unpack_from("<II", packet) != NMEA_HEADER:
        return None

    # Eight bytes of time, one status byte and a little-endian string length.
    length = struct.unpack_from("<I", packet, 17)[0]
    if length > len(packet) - 21:
        return None
    sentence = packet[21:21 + length].rstrip(b"\r\n\0")
    match = NMEA_PATTERN.fullmatch(sentence)
    if not match:
        return None

    checksum = 0
    for byte in match[1]:
        checksum ^= byte
    if checksum == int(match[2], 16):
        return sentence.decode("ascii")
    return None


def wait_for_daemon(sender):
    deadline = time.monotonic() + 30
    while True:
        try:
            sender.sendto(HAL_INIT, HAL_TO_MNL)
            return
        except ConnectionRefusedError:
            if time.monotonic() >= deadline:
                raise RuntimeError("mnld did not open its control socket") from None
            time.sleep(0.2)


def stop_session(sender, receiver):
    with contextlib.suppress(ConnectionRefusedError):
        sender.sendto(HAL_STOP, HAL_TO_MNL)
        # Drain pending reports so mnld can finish a burst before stopping.
        deadline = time.monotonic() + 5
        while time.monotonic() < deadline:
            try:
                if receiver.recv(65536) == ENGINE_OFF:
                    return
            except TimeoutError:
                continue
        print("mnld did not acknowledge GNSS engine shutdown", file=sys.stderr)


def has_position(fields):
    lat, ns, lon, ew = fields
    return (ns in ("N", "S") and ew in ("E", "W")
            and re.fullmatch(r"\d{4}(?:\.\d+)?", lat) is not None
            and re.fullmatch(r"\d{5}(?:\.\d+)?", lon) is not None
            and float(lat) <= 9000 and float(lat[2:]) < 60
            and float(lon) <= 18000 and float(lon[3:]) < 60)


class Summary:
    def __init__(self):
        self.counts = {"NMEA": 0, "GGA fixes": 0, "RMC fixes": 0, "GSV with satellites": 0}
        self.satellites = set()
        self.max_used = 0

    def add(self, sentence):
        self.counts["NMEA"] += 1
        fields = sentence.split("*", 1)[0].split(",")
        kind = fields[0][-3:]
        if kind == "GGA" and len(fields) > 7:
            if fields[6] in ("1", "2", "3", "4", "5") and has_position(fields[2:6]):
                self.counts["GGA fixes"] += 1
            if fields[7].isdigit() and len(fields[7]) <= 3:
                self.max_used = max(self.max_used, int(fields[7]))
        elif kind == "RMC" and len(fields) > 6:
            if fields[2] == "A" and has_position(fields[3:7]):
                self.counts["RMC fixes"] += 1
        elif kind == "GSV" and len(fields) >= 8 and fields[3].isdigit() and fields[3].strip("0"):
            self.counts["GSV with satellites"] += 1
            # The same satellite may be reported once per frequency.
            for i in range(4, len(fields) - 3, 4):
                if fields[i].isdigit() and len(fields[i]) <= 3:
                    self.satellites.add((fields[0][1:3], int(fields[i])))

    def __str__(self):
        totals = {**self.counts, "distinct SVs": len(self.satellites), "max used": self.max_used}
        return ", ".join(f"{key}={value}" for key, value in totals.items())


def capture(seconds, summary, stream=None):
    stats = Summary()
    received = False
    peer = select.poll()
    if stream is not None:
        stream.settimeout(3)
        peer.register(stream, select.POLLHUP | select.POLLERR)
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as receiver:
        receiver.bind(MNL_TO_HAL)
        receiver.settimeout(0.5)
        with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as sender:
            wait_for_daemon(sender)
            sender.sendto(HAL_START, HAL_TO_MNL)
            deadline = time.monotonic() + seconds if seconds else float("inf")
            interrupted = False
            try:
                while time.monotonic() < deadline:
                    if stream is not None and peer.poll(0):
                        return
                    try:
                        packet = receiver.recv(65536)
                    except TimeoutError:
                        continue
                    sentence = nmea_sentence(packet)
                    if sentence is None:
                        continue
                    received = True
                    if stream is not None:
                        try:
                            stream.sendall((sentence + "\r\n").encode("ascii"))
                        except (BrokenPipeError, ConnectionResetError, TimeoutError):
                            return
                    elif summary:
                        stats.add(sentence)
                    else:
                        print(sentence, flush=True)
            except KeyboardInterrupt:
                interrupted = True
            finally:
                stop_session(sender, receiver)
    if summary:
        print(stats)
    if interrupted:
        raise KeyboardInterrupt
    if not received:
        raise RuntimeError("no valid NMEA received")


def stop(_signum, _frame):
    raise KeyboardInterrupt


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=0, help="duration, 0 streams until interrupted")
    output = parser.add_mutually_exclusive_group()
    output.add_argument("--summary", action="store_true", help="print counts without coordinates")
    output.add_argument("--socket", action="store_true", help="stream to a connected systemd socket on stdin")
    args = parser.parse_args()
    if args.seconds < 0:
        parser.error("--seconds must be nonnegative")
    signal.signal(signal.SIGTERM, stop)
    try:
        if args.socket:
            with socket.socket(fileno=0) as stream:
                capture(args.seconds, False, stream)
        else:
            capture(args.seconds, args.summary)
    except KeyboardInterrupt:
        return 130
    except (OSError, RuntimeError) as error:
        print(error, file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
