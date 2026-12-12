#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

here=$(cd "$(dirname "$0")" && pwd)
base=$(realpath "${1:?pass the running kernel build directory}")
out=$(realpath -m "${2:?pass a separate output directory}")
tree=$(realpath "$base/source")
kbuild="$out/kbuild"
export ARCH=arm64 LLVM=1 LOCALVERSION=${LOCALVERSION:--waydroid}

[[ "$out/" != "$base/"* && "$base/" != "$out/"* ]]
grep -qx 'CONFIG_IIO=y' "$base/.config"
grep -qx 'CONFIG_OF_OVERLAY=y' "$base/.config"
grep -qx '# CONFIG_SPI is not set' "$base/.config"
test -s "$base/vmlinux.symvers"
mkdir -p "$kbuild"
cp "$base/.config" "$kbuild/.config"
make -C "$tree" O="$kbuild" -j"$(nproc)" modules_prepare
cmp "$base/.config" "$kbuild/.config"
cmp "$base/include/generated/utsrelease.h" "$kbuild/include/generated/utsrelease.h"
cp "$base/vmlinux.symvers" "$kbuild/Module.symvers"
make -C "$kbuild" W=1 M="$here" MO="$out/module" modules
cp "$base/include/config/kernel.release" "$out/"
cp "$here/degas-accelerometer.service" "$out/"
sha256sum "$base/.config" | cut -d' ' -f1 > "$out/config.sha256"
cd "$out"
sha256sum module/degas-accelerometer.ko kernel.release config.sha256 \
	degas-accelerometer.service > SHA256SUMS
sha256sum -c SHA256SUMS
