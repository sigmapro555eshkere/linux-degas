# Xiaomi 14T GNSS on Fedora

This package connects the MediaTek v051 receiver to GeoClue. It requires
the MT6897 LK device tree, this kernel's `conninfra` driver and the
phone's own HyperOS 3 installation in **slot A**. The GNSS firmware
interface and the Android property shim are specific to this setup.

A connection to `/run/degas-gnss.sock` starts a single receiver session.
The launcher mounts the phone's Android filesystems read-only and runs
`mnld` in a private mount and network namespace with temporary data.
If Fedora already has a read-only mount of `/mnt/vendor/nvdata`, the
launcher copies the GPS factory record into that session. The client
checks NMEA checksums and requests engine shutdown on disconnect.

## Build on the host

Use the running kernel's prepared arm64 build directory with a
`Module.symvers` containing the `conninfra` exports. Set `LOCALVERSION`
to match that kernel. The example uses Fedora kernel build #4. The
builder verifies the SHA-256 of the pinned [MediaTek source archive]
before applying the local patch. It needs LLVM, GNU make, curl, tar
and patch. Keep the kernel's LLVM toolchain and `lpdump` on PATH. Set
`NDK_BIN` to the Android NDK toolchain's bin directory for the Android
library only. Prepending it to PATH can select the wrong Clang for Kbuild.

On the phone, read the first MiB of `super` into a private file and
transfer it to the host outside the source tree. Keep that file and the
generated tables specific to this phone. Regenerate the tables after
an Android update if the metadata changes.

```sh
umask 077
sudo dd if=/dev/disk/by-partlabel/super bs=1M count=1 status=none > super-metadata.bin
```

From the kernel source root on the host, set `KBUILD_DIR` and
`SUPER_METADATA` to the build directory and transferred file. Use a
fresh output directory outside the kernel tree.

```sh
set -eu
src=tools/degas/gnss
out=$(mktemp -d)
stage="$out/install"
mkdir "$stage"
LOCALVERSION=-waydroid "$src/build.sh" "$KBUILD_DIR" "$out"
python3 -B -m unittest discover -s "$src" -v
python3 "$src/super-maps.py" "$SUPER_METADATA" "$stage"
"$NDK_BIN/aarch64-linux-android35-clang" -Wall -Wextra -Werror -fPIC -shared \
    "$src/gnss-properties.c" -ldl -o "$stage/gnss-properties.so"
cp "$out/gps_drv_dl_v051.ko" "$src/runtime.sh" "$src/nmea.py" \
    "$src/90-degas-gnss.conf" "$src/degas-gnss.socket" \
    "$src/degas-gnss@.service" "$stage/"
(cd "$stage" && sha256sum ./* > SHA256SUMS)
echo "$stage"
```

## Install on Fedora

Transfer only the printed staging directory to the phone. Fedora needs
GeoClue 2 with the `geoclue` account and NMEA support, systemd, Python 3,
Bash, util-linux, device-mapper, kmod and unzip. The kernel needs loop,
device-mapper linear, EROFS and ext4 support. Run the following in the
staging directory for a fresh installation.

```sh
set -eu
sha256sum -c SHA256SUMS
test "$(modinfo -F vermagic ./gps_drv_dl_v051.ko | cut -d' ' -f1)" = "$(uname -r)"
sudo dd if=/dev/disk/by-partlabel/super bs=1M count=1 status=none |
    sha256sum | cut -d' ' -f1 | cmp - super-metadata.sha256
lib=/usr/local/libexec/degas-gnss
sudo install -D -m 0644 gps_drv_dl_v051.ko \
    "/usr/lib/modules/$(uname -r)/updates/degas-gnss/gps_drv_dl_v051.ko"
sudo depmod -a
sudo install -d "$lib" /usr/local/sbin /etc/geoclue/conf.d
sudo install -m 0755 runtime.sh "$lib/"
sudo install -m 0644 nmea.py gnss-properties.so super-metadata.sha256 ./*-readonly.table "$lib/"
sudo ln -s "$lib/runtime.sh" /usr/local/sbin/degas-gnss
sudo install -m 0644 degas-gnss.socket degas-gnss@.service /etc/systemd/system/
sudo install -m 0644 90-degas-gnss.conf /etc/geoclue/conf.d/
sudo systemctl daemon-reload
sudo systemctl enable --now degas-gnss.socket
```

GeoClue reads its configuration on startup. The socket is accessible
only to its service account. Application permissions are unchanged.
To disable automatic activation, close location clients, run
`sudo systemctl disable --now degas-gnss.socket`, and remove
`/etc/geoclue/conf.d/90-degas-gnss.conf`. Reboot to replace a loaded
v051 module because the donor's character device teardown is incomplete.

## Check reception

With a clear view of the sky, check that `NConnections=0` before using
the exclusive diagnostic client. The summary omits coordinates.

```sh
systemctl show -p NConnections degas-gnss.socket
sudo degas-gnss --seconds 120 --summary
```

Look for nonzero `GGA fixes` and `RMC fixes`. The Xiaomi 14T received its
first position after 42.7 seconds in a five-minute socket test, with up
to 13 satellites used simultaneously. In a separate session GeoClue
returned a location after 40 seconds on a private D-Bus with only NMEA
enabled. Both receiver links closed after each session.

[MediaTek source archive]: https://github.com/mt6897-devs/android_vendor_mediatek_kernel_modules/tree/6bceb1b8e3444dd6caf80ad7470c9e57bbdcd1ab/connectivity/gps
