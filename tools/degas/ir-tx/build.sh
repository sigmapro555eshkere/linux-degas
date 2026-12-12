#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
base=$(realpath "${1:?pass the running kernel build directory}")
out=$(realpath -m "${2:?pass a separate output directory}")
tree=$(realpath "$base/source")
kbuild="$out/kbuild"
package="$out/package"
export ARCH=arm64 LLVM=1 LOCALVERSION=${LOCALVERSION:--waydroid}

[[ "$out/" != "$base/"* && "$base/" != "$out/"* ]]
grep -qx 'CONFIG_RC_CORE=m' "$base/.config"
grep -qx '# CONFIG_LIRC is not set' "$base/.config"
grep -qx 'CONFIG_OF_OVERLAY=y' "$base/.config"
grep -qx '# CONFIG_MODVERSIONS is not set' "$base/.config"
grep -qx '# CONFIG_MEDIA_SUPPORT is not set' "$base/.config"
grep -qx '# CONFIG_MEDIA_CEC_RC is not set' "$base/.config"
diff -u <(printf '%s\n' CONFIG_IR_GPIO_CIR=m CONFIG_IR_MESON=m \
	CONFIG_IR_SUNXI=m CONFIG_RC_CORE=m CONFIG_RC_MAP=m) \
	<(grep -E '^CONFIG_(IR|RC)_[A-Z0-9_]+=m$' "$base/.config" | sort)
test -s "$base/vmlinux.o"
mkdir -p "$kbuild" "$package"

cp "$base/.config" "$kbuild/.config"
"$tree/scripts/config" --file "$kbuild/.config" -e LIRC -m IR_GPIO_TX
make -C "$tree" O="$kbuild" olddefconfig
"$tree/scripts/diffconfig" "$base/.config" "$kbuild/.config" | tee "$out/config.diff"
diff -u <(printf ' LIRC n -> y\n+IR_GPIO_TX m\n') "$out/config.diff"

make -C "$tree" O="$kbuild" -j"$(nproc)" modules_prepare
cmp "$base/include/generated/utsrelease.h" "$kbuild/include/generated/utsrelease.h"
cp --reflink=auto "$base/vmlinux.o" "$kbuild/vmlinux.o"

# CONFIG_LIRC changes the layout of struct rc_dev. Build the receivers
# alongside rc-core so they continue to use matching field offsets.
rcdir=drivers/media/rc
modules=("$rcdir"/{rc-core,gpio-ir-tx,gpio-ir-recv,meson-ir,sunxi-cir}.ko)
make -C "$tree" O="$kbuild" W=1 -j"$(nproc)" "${modules[@]}"
make -C "$kbuild" W=1 M="$here" MO="$out/overlay" modules

cd "$kbuild"
cp "${modules[@]}" "$out/overlay/degas-ir-tx.ko" "$package/"
cp "$here"/{72-degas-ir-tx.rules,degas-ir-tx.service} "$package/"
cd "$package"
cp "$base/include/config/kernel.release" .
sha256sum "$base/.config" | cut -d' ' -f1 > config.sha256
sha256sum *.ko kernel.release config.sha256 72-degas-ir-tx.rules degas-ir-tx.service > SHA256SUMS
sha256sum -c SHA256SUMS
