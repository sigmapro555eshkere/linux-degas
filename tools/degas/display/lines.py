#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Scroll a terminal for 25 seconds at a target rate of 240 lines/s."""

import os
import time

start = time.monotonic()
index = 0
while (now := time.monotonic()) < start + 25:
    target = int((now - start) * 240)
    if index <= target:
        line = f"Degas  {index:05d}  |" + "-" * (index % 32) + ">\n"
        os.write(1, line.encode())
        index = target + 1
    time.sleep(max(0, start + index / 240 - time.monotonic()))
