# SPDX-License-Identifier: GPL-2.0-only
import contextlib
import functools
import operator
import os
import socket
import struct
import threading
import unittest
from unittest.mock import patch

import nmea


def packet(body):
    checksum = functools.reduce(operator.xor, body)
    sentence = b"$%s*%02X" % (body, checksum)
    raw = sentence + b"\r\n\0"
    return struct.pack("<IIQBI", *nmea.NMEA_HEADER, 0, 0, len(raw)) + raw, sentence


class TestNmea(unittest.TestCase):
    def test_hal_frames(self):
        frame, sentence = packet(b"GNGGA,120000,,,,,0,00,,,,,,,")
        self.assertEqual(nmea.nmea_sentence(frame), sentence.decode())
        self.assertIsNone(nmea.nmea_sentence(frame[:-1]))
        self.assertIsNone(nmea.nmea_sentence(frame.replace(b"GNGGA", b"GPGGA")))
        self.assertIsNone(nmea.nmea_sentence(b"\0" * 8 + frame[8:]))
        self.assertIsNone(nmea.nmea_sentence(b""))

    def test_fix_and_satellite_counts(self):
        stats = nmea.Summary()
        for body in (
            b"GNGGA,120000,,,,,0,00,,,,,,,",
            b"GNGGA,120001,,,,,1,00,,,,,,,",
            b"GNRMC,120001,V,,,,,,,,,,",
            b"GNRMC,120002,A,9999.1,N,02000.0,E,,,,,,",
            b"GNGGA,120003,0100.0,N,02000.0,E,1,05,1,0,M,,,,",
            b"GNRMC,120003,A,0100.0,N,02000.0,E,,,,,,",
            b"GPGSV,1,1,00,1",
            b"GPGSV,1,1,2,25,,,30.3,28,,,29.3,1",
            b"GPGSV,1,1,1,25,,,19.1,8",
            b"GLGSV,1,1,1,79,,,32.9,1",
        ):
            stats.add(nmea.nmea_sentence(packet(body)[0]))
        self.assertEqual(str(stats), "NMEA=10, GGA fixes=1, RMC fixes=1, "
                         "GSV with satellites=3, distinct SVs=3, max used=5")

    def test_socket_and_stop(self):
        prefix = b"\0gnss-test-" + os.urandom(8)
        tx, rx = socket.socketpair()
        errors = []

        def capture():
            try:
                nmea.capture(4, False, tx)
            except Exception as error:
                errors.append(error)

        with contextlib.ExitStack() as stack:
            stack.enter_context(tx)
            stack.enter_context(rx)
            hal = stack.enter_context(socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
            stack.enter_context(patch.object(nmea, "HAL_TO_MNL", prefix + b"in"))
            stack.enter_context(patch.object(nmea, "MNL_TO_HAL", prefix + b"out"))
            hal.bind(nmea.HAL_TO_MNL)
            hal.settimeout(2)
            rx.settimeout(2)
            worker = threading.Thread(target=capture, daemon=True)
            worker.start()
            self.assertEqual(hal.recv(128), nmea.HAL_INIT)
            self.assertEqual(hal.recv(128), nmea.HAL_START)
            frame, sentence = packet(b"GLGSV,1,1,1,79,,,32.9,1")
            hal.sendto(frame, nmea.MNL_TO_HAL)
            self.assertEqual(rx.recv(256), sentence + b"\r\n")
            rx.close()
            self.assertEqual(hal.recv(128), nmea.HAL_STOP)
            hal.sendto(frame, nmea.MNL_TO_HAL)
            hal.sendto(struct.pack("<IIII", 1, 102, 4, 2), nmea.MNL_TO_HAL)
            self.assertTrue(worker.is_alive())
            hal.sendto(struct.pack("<IIII", 1, 102, 4, 4), nmea.MNL_TO_HAL)
            worker.join(2)
            self.assertFalse(worker.is_alive())
            self.assertFalse(errors)


if __name__ == "__main__":
    unittest.main()
