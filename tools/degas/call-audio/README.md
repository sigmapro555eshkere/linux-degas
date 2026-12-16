# Cellular call audio on Xiaomi 14T

The MT6897 AFE routes the internal microphone and both speakers to MD1.
The service prepares both directions of `hw:X14T,4` at 48 kHz, S32_LE.
Speech stays on the hardware interconnect. The service limits initial
amplifier gain to −24 dB. PipeWire volume does not control this path.
There is no dedicated earpiece mode or Bluetooth routing.

## Prerequisites

The tested Fedora 45 setup has a working X14T speaker and microphone
profile (PCM 0 and 2), `degas-audio.service`, the MediaTek CCCI owner,
ModemManager with voice support on `ttyCCCI0` and Plasma Mobile running
as `degas` (UID 1000). The service uses systemd OpenFile, Python 3,
dbus-python, PyGObject, amixer and libasound.

## Build and test

For the modular [suspend kernel](../sleep/README.md), set `K` to the
absolute path of its prepared build directory with Module.symvers and
`OUT` to a new directory outside the kernel tree. From the source root
run the following commands with the same LOCALVERSION as the target.

```sh
python3 -B tools/degas/call-audio/test_voice.py -v
make -C "$K" ARCH=arm64 LLVM=1 LOCALVERSION=-waydroid-sleep \
    M="$PWD/sound/soc/mediatek/mt6897" MO="$OUT" W=1 \
    KCFLAGS="-fdebug-prefix-map=$OUT=." \
    snd-soc-mt6897-afe.ko mt6897-degas.ko
for module in snd-soc-mt6897-afe.ko mt6897-degas.ko; do
    llvm-strip -g "$OUT/$module"
done
```

Check both modules' vermagic against the installed pair. Compare the
build's .config with the decompressed /proc/config.gz on the phone.

## Install on Fedora

1. Back up the two modules and `/usr/libexec/mtk-ccci/mdinit.py`.
   In `/usr/lib/modules/$(uname -r)/degas-audio/` replace
   `snd-soc-mt6897-afe.ko` and `mic/mt6897-degas.ko`. Keep the separate
   speaker-only card in the parent directory.
2. Apply [mdinit.patch](mdinit.patch) with `patch -p1` from
   `/usr/libexec/mtk-ccci/`. This frees the exclusive speech port
   `/dev/ccci_aud` from the diagnostic reader. Leave the modem owner
   running until reboot.
3. Install calls.py, route.py and speech.py in
   `/usr/libexec/degas-call-audio/` and [the unit](degas-call-audio.service)
   in `/etc/systemd/system/`. Run `systemctl daemon-reload` and
   `systemctl enable degas-call-audio.service`, then reboot into Linux.

## Verify and roll back

Check `journalctl -b -u degas-call-audio` for `watching MD1 calls`.
On the tested phone the service answered MD_ALIVE and started monitoring
calls before multi-user.target. Both directions of PCM 4 stay closed
between calls.

Check the microphone button in Plasma Dialer after reboot. DialerUtils
reported mute enabled even with the PipeWire source unmuted. The service
keeps the uplink muted during outgoing ringback and whenever it cannot
read the dialer's mute state. During an active call, check for ACKs
af20, af03, af02 and `uplink enabled` with the microphone on. Verify
audibility in both directions. Hangup should produce af21 and
`speech closed`.

To roll back after a call ends, run
`systemctl disable --now degas-call-audio.service`, restore both modules
and mdinit.py from the backup, then reboot.
