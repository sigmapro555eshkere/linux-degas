#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ ${1:-} != --private ]]; then
    exec unshare --mount --net --propagation private -- "$0" --private "$@"
fi
shift
test "$(id -u)" = 0
exec 9>/run/lock/degas-gnss.lock
flock -n 9 || { echo "A degas GNSS session is already running" >&2; exit 1; }

stage=$(dirname -- "$(realpath -- "$0")")
actual=$(dd if=/dev/disk/by-partlabel/super bs=1M count=1 status=none | sha256sum | cut -d' ' -f1)
if [[ $actual != "$(cat "$stage/super-metadata.sha256")" ]]; then
    echo "Android super metadata changed. Regenerate the read-only maps." >&2
    exit 1
fi
if [[ ! -c /dev/gpsdl0 || ! -c /dev/gpsdl1 || ! -c /dev/gps_emi ]]; then
    modprobe gps_drv_dl_v051
fi
umask 077
work=$(mktemp -d)
root=$work/root
mkdir "$root"
mounts=()
mappings=()
daemon=
client=
cleanup() {
    local i pid image
    for pid in "$client" "$daemon"; do
        if [[ -n $pid ]]; then
            kill "$pid" 2>/dev/null || true
            wait "$pid" 2>/dev/null || true
        fi
    done
    for ((i=${#mounts[@]}-1;i>=0;i--)); do umount "${mounts[i]}" || true; done
    for ((i=${#mappings[@]}-1;i>=0;i--)); do dmsetup remove "${mappings[i]}" || true; done
    for image in "$work/"*.img; do
        [[ ! -f $image ]] || unlink "$image"
    done
    rmdir "$root" "$work"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

mount_part() {
    local part=$1 destination=$2 name
    name=degas-gps-runtime-$part
    dmsetup create "$name" --readonly "$stage/$part-readonly.table"
    mappings+=("$name")
    test "$(blockdev --getro "/dev/mapper/$name")" = 1
    mount -t erofs -o ro,nosuid,nodev "/dev/mapper/$name" "$destination"
    mounts+=("$destination")
}
mount_part system "$root"
mount_part vendor "$root/vendor"
mount_part system_ext "$root/system_ext"
mount_part product "$root/product"
mount_part odm "$root/odm"
mount -t tmpfs -o nosuid,nodev tmpfs "$root/apex"
mounts+=("$root/apex")

for name in com.android.runtime com.android.i18n com.android.conscrypt com.android.tzdata; do
    mkdir "$root/apex/$name"
    unzip -p "$root/system/apex/$name.apex" apex_payload.img > "$work/$name.img"
    fs=$(blkid -s TYPE -o value "$work/$name.img")
    case "$fs" in
        ext4) mount -t ext4 -o loop,ro,noload,nosuid,nodev "$work/$name.img" "$root/apex/$name" ;;
        erofs) mount -t erofs -o loop,ro,nosuid,nodev "$work/$name.img" "$root/apex/$name" ;;
        *) echo "Unsupported APEX filesystem $fs" >&2; exit 1 ;;
    esac
    mounts+=("$root/apex/$name")
done

libraries=/vendor/lib64/mt6897:/vendor/lib64/hw:/vendor/lib64:/odm/lib64:/system_ext/lib64:/product/lib64:/system/lib64:/apex/com.android.runtime/lib64/bionic:/apex/com.android.i18n/lib64:/apex/com.android.conscrypt/lib64
mount -t tmpfs -o nosuid,size=32m tmpfs "$root/dev"
mounts+=("$root/dev")
mount -t tmpfs -o nosuid,nodev,size=64m tmpfs "$root/data"
mounts+=("$root/data")
install -d -o 1000 -g 1000 -m 0770 "$root/dev/socket" "$root/data/vendor/gps" "$root/data/agps_supl"
install -m 0644 "$stage/gnss-properties.so" "$root/data/gnss-properties.so"
# Use only the GPS record from Fedora's existing read-only modem mount.
record=/mnt/vendor/nvdata/APCFG/APRDEB/GPS
if [[ -f $record && ! -L $record && $(stat -c %s "$record") == 54 ]] &&
    findmnt -rn -M /mnt/vendor/nvdata -O ro >/dev/null; then
    install -o root -g 1000 -m 0440 "$record" "$root/data/gps-factory"
fi
for node in null zero random urandom gpsdl0 gpsdl1 gps_emi; do
    read -r major minor < <(stat -c '%t %T' "/dev/$node")
    mknod -m 0600 "$root/dev/$node" c "$((16#$major))" "$((16#$minor))"
    chown 1000:1000 "$root/dev/$node"
done

env -i PATH=/usr/bin:/usr/sbin LD_LIBRARY_PATH="$libraries" chroot --userspec=1000:1000 --groups=1000 \
    "$root" /system/bin/env LD_PRELOAD=/data/gnss-properties.so /vendor/bin/mnld 9>&- </dev/null >&2 &
daemon=$!
# Preserve a socket passed on stdin across the background launch.
exec 8<&0
python3 "$stage/nmea.py" "$@" 9>&- 0<&8 8<&- &
client=$!
exec 8<&-
finished=
status=0
wait -n -p finished "$client" "$daemon" || status=$?
if [[ $finished == "$daemon" ]]; then
    daemon=
    echo "mnld exited before the GNSS session ended" >&2
    exit 1
fi
client=
exit "$status"
