# SPDX-License-Identifier: GPL-2.0-only
"""Hold the Xiaomi 14T hostless speech path for the lifetime of a call."""

import ctypes as C
import fcntl
import re
import subprocess
from contextlib import ExitStack, contextmanager
from pathlib import Path


# Use the Mic settings from Xiaomi_14T/HiFi.conf. The UL0 and DL0 routes and
# PCMs belong to PipeWire. Only PCM_1 takes part in the modem connection.
MIC = {
    "MISO0_MUX": "UL1_CH1",
    "MISO1_MUX": "UL1_CH1",
    "ADC_L_Mux": "Left Preamplifier",
    "PGA_L_Mux": "AIN0",
    "PGA1 Volume": "2",
}
UPLINK = ("PCM_1_PB_CH1 ADDA_UL_CH1", "PCM_1_PB_CH2 ADDA_UL_CH1")
DOWNLINK = ("I2SOUT0_CH1 PCM_1_CAP_CH1", "I2SOUT0_CH2 PCM_1_CAP_CH1")
VOLUMES = ("Left PCM Playback Volume", "Right PCM Playback Volume")
# The modem bypasses software volume. aw88261.c uses -90 dB + 0.25 dB/step.
MAX_VOLUME = 264  # -24 dB


def _control(name, value=None):
    """Read one scalar ALSA control, optionally setting and verifying it."""
    action = ["cget", f"name={name}"] if value is None else ["cset", f"name={name}", value]
    output = subprocess.check_output(
        ["amixer", "-c", "X14T", *action], text=True, timeout=3
    )
    match = re.search(r"^\s*: values=(on|off|[0-9]+)$", output, re.M)
    if not match:
        raise OSError(f"unexpected amixer result for {name}")
    items = dict(re.findall(r"; Item #(\d+) '([^']+)'", output))
    current = items.get(match[1], match[1])
    if value is not None and value != current:
        raise OSError(f"{name} read back {current}, expected {value}")
    return current


def _restore(name, before, applied):
    # Keep changes made by the user or WirePlumber during the call.
    if _control(name) == applied:
        _control(name, before)


def _prepare(stack, stream, channels):
    alsa = C.CDLL("libasound.so.2")
    alsa.snd_strerror.restype = C.c_char_p

    def check(rc):
        if rc < 0:
            raise OSError(-rc, alsa.snd_strerror(rc).decode())
        return rc

    pcm = C.c_void_p()
    # SND_PCM_NONBLOCK prevents waiting on a busy modem device.
    check(alsa.snd_pcm_open(C.byref(pcm), b"hw:X14T,4", stream, 1))
    stack.callback(alsa.snd_pcm_close, pcm)
    fmt = check(alsa.snd_pcm_format_value(b"S32_LE"))
    # RW_INTERLEAVED, no resampling. Hostless DAPM only needs PREPARED.
    check(alsa.snd_pcm_set_params(pcm, fmt, 3, channels, 48000, 0, 100000))
    check(alsa.snd_pcm_prepare(pcm))
    if alsa.snd_pcm_state(pcm) != 2:
        raise OSError("Modem Speech PCM did not reach PREPARED")


@contextmanager
def route():
    """Yield a callable mute(bool). Exit after the modem has stopped speech."""
    with ExitStack() as stack:
        info = stack.enter_context(Path("/proc/asound/X14T/pcm4p/info").open())
        fcntl.flock(info, fcntl.LOCK_EX | fcntl.LOCK_NB)
        if "Modem Speech" not in info.read():
            raise OSError("X14T PCM 4 is not Modem Speech")

        for name in (*VOLUMES, *MIC):
            before = _control(name)
            target = str(min(int(before), MAX_VOLUME)) if name in VOLUMES else MIC[name]
            if target != before:
                stack.callback(_restore, name, before, target)
                _control(name, target)

        # ASoC resolves the backends on open. On teardown close the streams
        # first, disconnect the modem, then restore the shared codec controls.
        for name in (*DOWNLINK, *UPLINK):
            stack.callback(_control, name, "off")
            _control(name, "on")
        _prepare(stack, 0, 2)
        _prepare(stack, 1, 1)

        # A profile change can reset the amplifier gain during power-up.
        for name in VOLUMES:
            if int(_control(name)) > MAX_VOLUME:
                _control(name, str(MAX_VOLUME))

        def mute(enabled):
            if info.closed:
                raise RuntimeError("speech route already closed")
            for name in UPLINK:
                _control(name, "off" if enabled else "on")

        yield mute
