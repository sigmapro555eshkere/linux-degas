# Xiaomi 14T infrared transmitter

The LK tree assigns the active-high IR LED to GPIO119. This companion
overlay binds the stock `gpio-ir-tx` driver and exposes the transmitter
through LIRC. The package includes a matching `rc-core` and the
configured receiver modules because enabling LIRC changes `struct rc_dev`.

Build against the output directory of the running arm64 kernel. The
directory needs its original source link, configuration and `vmlinux.o`.

```sh
tools/degas/ir-tx/build.sh /path/to/kernel-output /path/to/ir-output
```

In Fedora, run the following from the generated `package/` directory.

```sh
sha256sum -c SHA256SUMS &&
test "$(uname -r)" = "$(cat kernel.release)" &&
test "$(gzip -dc /proc/config.gz | sha256sum | cut -d' ' -f1)" = "$(cat config.sha256)" &&
sudo install -d "/usr/lib/modules/$(uname -r)/updates/degas-ir-tx" &&
sudo install -m 0644 ./*.ko "/usr/lib/modules/$(uname -r)/updates/degas-ir-tx/" &&
sudo depmod -a &&
sudo install -m 0644 72-degas-ir-tx.rules /etc/udev/rules.d/ &&
sudo install -m 0644 degas-ir-tx.service /etc/systemd/system/ &&
sudo udevadm control --reload &&
sudo systemctl daemon-reload
```

If `rc_core` is already loaded from the previous package, reboot Fedora
before enabling the new service so all consumers use a consistent ABI.
Then run `sudo systemctl enable --now degas-ir-tx.service`. The udev
rule gives the active local user access. Find the LIRC node below
`/sys/bus/platform/devices/ir-led/rc/` and query it with
`ir-ctl --device=/dev/lircN --features`.

On Xiaomi 14T, the service started after reboot and LIRC accepted a full
38 kHz NEC frame from the local user. GPIO119 levels changed during the
transmission and returned low afterward. Optical output and decoding
still need an external receiver.

To remove the package, disable and stop `degas-ir-tx.service`, remove
the unit, udev rule and modules under `updates/degas-ir-tx`, then run
`sudo depmod -a`, `sudo systemctl daemon-reload` and reboot.
