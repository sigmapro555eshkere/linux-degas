# Xiaomi 14T accelerometer

The MT6897 sensor firmware describes the LSM6DSV on SCP SPI1. The
companion module drives GPIO54–57 in SPI mode 0 and exposes the three
accelerometer axes through IIO on the Fedora bring-up kernel. It checks
that the SCP has no driver and both harts report zero status and PC.
The overlay restores the SCP pin mux on removal, and the IIO mount
matrix aligns the sensor axes with the display.

Build against the output directory of the running arm64 kernel. The
directory needs its original source link, configuration and
`vmlinux.symvers`.

```sh
tools/degas/accelerometer/build.sh /path/to/kernel-output /path/to/accel-output
```

In Fedora, run the following from the generated output directory.

```sh
sha256sum -c SHA256SUMS &&
test "$(uname -r)" = "$(cat kernel.release)" &&
test "$(gzip -dc /proc/config.gz | sha256sum | cut -d' ' -f1)" = "$(cat config.sha256)" &&
sudo install -D -m 0644 module/degas-accelerometer.ko \
    "/usr/lib/modules/$(uname -r)/updates/degas-accelerometer/degas-accelerometer.ko" &&
sudo install -m 0644 degas-accelerometer.service /etc/systemd/system/ &&
sudo depmod -a &&
sudo systemctl daemon-reload &&
sudo systemctl enable --now degas-accelerometer.service
```

Look for `lsm6dsv_accel` under `/sys/bus/iio/devices/`. On Fedora,
`sudo monitor-sensor` reports changes through `iio-sensor-proxy`.
KWin uses those readings to rotate the internal `DSI-1` panel when
auto-rotation is enabled. Portrait and landscape rotation and the
accelerometer service after reboot were verified on Xiaomi 14T.

To remove the module, disable and stop `degas-accelerometer.service`,
remove the installed unit and module, then run `sudo depmod -a` and
`sudo systemctl daemon-reload`.
