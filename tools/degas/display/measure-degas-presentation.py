#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Measure 120 Hz Plasma pacing on degas using wp_presentation.

Run in the active Wayland session. The default submits on wl_surface.frame.
An optional positive integer selects a fixed submission frequency in Hz.
Output is a summary followed by raw (timestamp_ns, refresh_ns, seq, flags).
"""
import array
import os
from pathlib import Path
import select
import socket
import statistics
import struct
import sys
import time

run_dir = Path(os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{os.getuid()}"))
display = os.environ.get("WAYLAND_DISPLAY", "wayland-1")
sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
sock.settimeout(4)
sock.connect(str(run_dir / display))
stream = sock.makefile("rb", buffering=0)
submit_hz = int(sys.argv[1]) if len(sys.argv) > 1 else 0
submit_period = 1 / submit_hz if submit_hz else 0


def words(*values):
    return struct.pack(f"={len(values)}I", *values)


def string(value):
    encoded = value.encode() + b"\0"
    return words(len(encoded)) + encoded.ljust((len(encoded) + 3) & ~3, b"\0")


def send(obj, opcode, *payload, fd=None):
    body = b"".join(words(x) if isinstance(x, int) else x for x in payload)
    msg = words(obj, ((len(body) + 8) << 16) | opcode) + body
    if fd is None:
        sock.sendall(msg)
    elif sock.sendmsg([msg], [(socket.SOL_SOCKET, socket.SCM_RIGHTS, array.array("i", [fd]))]) != len(msg):
        raise RuntimeError("partial Wayland request")


def receive_exactly(size):
    result = bytearray()
    while len(result) < size:
        chunk = stream.read(size - len(result))
        if not chunk:
            raise RuntimeError("compositor disconnected")
        result.extend(chunk)
    return bytes(result)


def receive():
    obj, code = struct.unpack("=II", receive_exactly(8))
    payload = receive_exactly((code >> 16) - 8)
    opcode = code & 0xFFFF
    if (obj, opcode) == (1, 0):
        raise RuntimeError(f"Wayland protocol error: {payload!r}")
    if (obj, opcode) == (6, 0):  # xdg_wm_base.ping
        send(6, 3, payload)
    return obj, opcode, payload


send(1, 1, 2)  # wl_display.get_registry
send(1, 0, 3)  # wl_display.sync
wanted = {"wl_compositor": (4, 4), "wl_shm": (5, 1),
          "xdg_wm_base": (6, 1), "wp_presentation": (7, 1)}
globals_by_name = {}
while True:
    obj, op, data = receive()
    if (obj, op) == (3, 0):
        break
    if (obj, op) == (2, 0):
        name, size = struct.unpack_from("=II", data)
        interface = data[8:8 + size - 1].decode()
        version, = struct.unpack_from("=I", data, 8 + ((size + 3) & ~3))
        if interface in wanted:
            globals_by_name[interface] = (name, version)
if set(wanted) != set(globals_by_name):
    raise RuntimeError(f"Wayland globals missing: {set(wanted) - set(globals_by_name)}")
for interface, (target, requested) in wanted.items():
    name, version = globals_by_name[interface]
    send(2, 0, name, string(interface), min(version, requested), target)

send(4, 0, 8)  # wl_compositor.create_surface
send(6, 2, 9, 8)  # xdg_wm_base.get_xdg_surface
send(9, 1, 10)  # xdg_surface.get_toplevel
send(10, 2, string("Degas compositor test"))
send(10, 3, string("degas-compositor-test"))
send(8, 6)  # wl_surface.commit
while True:
    obj, op, data = receive()
    if (obj, op) == (9, 0):
        send(9, 4, data)  # xdg_surface.ack_configure
        break

width, height = 640, 800
stride = width * 4
length = stride * height
buffers = (12, 13, 14)
fd = os.memfd_create("degas-animation", os.MFD_CLOEXEC)
try:
    for color in (0xEF52789D, 0xEF52799D, 0xEF53789C):
        data = words(color) * (width * height)
        if os.write(fd, data) != len(data):
            raise RuntimeError("partial Wayland shm write")
    send(5, 0, 11, length * len(buffers), fd=fd)
    for index, obj in enumerate(buffers):
        send(11, 0, obj, length * index, width, height, stride, 0)
    send(11, 1)
finally:
    os.close(fd)

free = list(buffers)
frame_callback = None
feedback = set()
presented = []
discarded = 0
serial = 15
next_submit = time.monotonic()
deadline = next_submit + 40
while len(presented) < 1210 and time.monotonic() < deadline:
    now = time.monotonic()
    if free and (now >= next_submit if submit_hz else frame_callback is None):
        send(8, 1, free.pop(0), 0, 0)  # wl_surface.attach
        send(8, 2, 0, 0, width, height)  # wl_surface.damage
        if submit_hz:
            next_submit = max(next_submit + submit_period, now)
        else:
            frame_callback = serial
            send(8, 3, frame_callback)  # wl_surface.frame
            serial += 1
        feedback.add(serial)
        send(7, 1, 8, serial)  # wp_presentation.feedback
        serial += 1
        send(8, 6)
    if submit_hz:
        now = time.monotonic()
        wait_until = min(next_submit, deadline) if free else deadline
        if not select.select([sock], [], [], max(0, wait_until - now))[0]:
            continue
    obj, op, data = receive()
    if (obj, op) == (9, 0):
        send(9, 4, data)
    elif (obj, op) == (10, 1):
        break
    elif (obj, op) == (frame_callback, 0):
        frame_callback = None
    elif obj in buffers and op == 0:
        free.append(obj)
    elif obj in feedback and op == 1:
        feedback.remove(obj)
        high, low, nsec, refresh, seq_hi, seq_lo, flags = struct.unpack("=7I", data)
        stamp = ((high << 32) + low) * 1_000_000_000 + nsec
        presented.append((stamp, refresh, (seq_hi << 32) + seq_lo, flags))
    elif obj in feedback and op == 2:
        feedback.remove(obj)
        discarded += 1

if len(presented) < 1210:
    raise RuntimeError(f"Only {len(presented)} presentations")
values = presented[10:]
intervals = [(b[0] - a[0]) / 1e6 for a, b in zip(values, values[1:])]
print(f"presentations={len(values)} discarded={discarded} fps={1000/statistics.mean(intervals):.2f} "
      f"p50_ms={statistics.median(intervals):.3f} "
      f"p95_ms={statistics.quantiles(intervals, n=20, method='inclusive')[18]:.3f} "
      f"p99_ms={statistics.quantiles(intervals, n=100, method='inclusive')[98]:.3f} "
      f"max_ms={max(intervals):.3f} late_120hz={sum(ms > 12.5 for ms in intervals)}")
for value in values:
    print(*value)
