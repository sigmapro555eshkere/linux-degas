#!/usr/bin/python3
# SPDX-License-Identifier: GPL-2.0-only
"""Measure whole-screen DSI throughput during an existing application workload."""

import argparse
from pathlib import Path
import time

ROOT = Path("/sys/kernel/degas-disp")


def sample():
    if (ROOT / "pipeline").read_text().strip() != "1":
        raise SystemExit("The P2 frame pipeline is disabled")
    # Reading pipeline_stats drains the pending transfer. Only sample at
    # the boundaries so this does not serialize the transfers under test.
    data = (ROOT / "pipeline_stats").read_text()
    stamp = time.monotonic()
    fields = dict(item.split("=") for item in data.split())
    return stamp, {key: int(value) for key, value in fields.items()}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--delay", type=int, default=0, help="warm-up seconds")
    parser.add_argument("--seconds", type=int, default=10, help="sample duration")
    args = parser.parse_args()
    if args.delay < 0 or args.seconds < 1:
        parser.error("use a non-negative delay and a positive duration")

    time.sleep(args.delay)
    start, before = sample()
    time.sleep(args.seconds)
    stop, after = sample()
    delta = {key: after[key] - value for key, value in before.items()}
    elapsed = stop - start
    print(f"seconds={elapsed:.3f}", *(f"{k}={v}" for k, v in delta.items()))
    if delta["errors"] or delta["started"] != delta["done"] or min(delta.values()) < 0:
        raise SystemExit("Inconsistent transfers or counter reset")
    print(f"DSI updates/s={delta['done'] / elapsed:.2f}")


if __name__ == "__main__":
    main()
