# linux-degas

> **Experimental branch `experimental/degas-goodix` — untested on device.**
> The [Goodix GT9916 and N12A 42 changes](tools/degas/display/README.md)
> have only been built and tested on the host. Hardware results below
> refer to earlier builds of the base port.

Linux kernel sources for the Xiaomi 14T (degas, MediaTek MT6897).

The `degas-base` branch contains the Linux 7.3.5 release archive.
The `degas-bringup` branch contains the Xiaomi 14T port on top of that release.

The MediaTek connectivity and modem code in
`drivers/misc/mediatek/{connectivity,eccci,ccci_util,ccmni}` was imported from
the `degas` branch of [nyxianglyph/linux_xiaomi_degas], a fork of
[MT6895-Mainline/linux]. The donor archive identifies commit
`fa3ee90f65ab5748d3698a4b8a150c95a42de6a2`. This tree also includes local
adaptations to those drivers.

## P2 display at 120 Hz

The optional display pipeline overlaps the next EFI framebuffer copy with
the previous DSI transfer. It is specific to the P2 panel at 120 Hz. Both
the pipeline and its temporary CPU frequency request default to off.

See [the Fedora setup and frame measurements](tools/degas/display/README.md)
for the KWin settings, workloads and recovery steps.

## Cellular calls on Fedora

The [call audio service](tools/degas/call-audio/README.md) connects
ModemManager and Plasma Dialer to the MT6897 modem speech path.
Check the dialer microphone button after reboot. It can start muted
even when the PipeWire microphone is on.

## GNSS on Fedora

The [GNSS package](tools/degas/gnss/README.md) builds the MediaTek v051
module and connects the phone's HyperOS 3 receiver daemon to GeoClue
through a local socket. The tested setup uses Android slot A. On the
Xiaomi 14T, GeoClue obtained a position in 40 seconds with network
location sources disabled.

## NFC on Fedora

The LK device tree describes the NXP controller at address `0x28` on
I²C3. Fedora's GPIO-only MT6897 pinctrl setup uses the companion module
in `tools/degas/nfc/` for the I²C bus and polls the controller's data-ready
GPIO. The module checks the LK wiring and refuses to load if the native
I²C3 adapter is already registered.

Build from the kernel source directory using the configured build directory
and matching module symbols. The Fedora #17 configuration has
`CONFIG_I2C_GPIO=y`, `CONFIG_OF_OVERLAY=y`, and
`CONFIG_NFC_NXP_NCI_I2C=m`.

```sh
make -C "$KBUILD_DIR" ARCH=arm64 LLVM=1 \
    net/rfkill/rfkill.ko net/nfc/nfc.ko net/nfc/nci/nci.ko \
    drivers/nfc/nxp-nci/nxp-nci.ko drivers/nfc/nxp-nci/nxp-nci_i2c.ko
make -C "$KBUILD_DIR" ARCH=arm64 LLVM=1 M="$PWD/tools/degas/nfc" \
    MO="$OUT_DIR" modules
```

Pass the same `LOCALVERSION` used for the target kernel to both builds.
Use the `nxp-nci` and `nxp-nci_i2c` modules from this revision with the
companion `degas-nfc` module. Install them in the matching kernel's module
tree and run `depmod`. The included Fedora unit starts NFC after
`degas-radio-pinctrl.service`.

On the Xiaomi 14T, Fedora #17 registered `nfc0`, completed NCI
initialization, and detected a tag before reboot. The unit registered
`nfc0` and NCI initialization passed again after reboot. The tested tag
reported `SAK=0x08`, consistent with MIFARE Classic 1K. NDEF write
attempts through neard returned `ENOSPC` for that tag.

See [COPYING](COPYING) and [LICENSES](LICENSES) for the kernel license and
the individual source files for their copyright and license notices.

[nyxianglyph/linux_xiaomi_degas]: https://github.com/nyxianglyph/linux_xiaomi_degas
[MT6895-Mainline/linux]: https://github.com/MT6895-Mainline/linux
