#!/bin/bash
set -euo pipefail

workspace=$(realpath -e -- "${1:?expected the CI workspace directory}")
if [[ "$workspace" == / ]]; then
    printf 'Refusing to use / as the CI workspace\n' >&2
    exit 1
fi
rootfs=$workspace/rootfs
assets=$workspace/extra_scripts

if [[ -L "$rootfs" ]]; then
    printf 'Refusing to customize a rootfs symlink: %s\n' "$rootfs" >&2
    exit 1
fi
for directory in "$rootfs"/{sys,dev,proc}; do
    if [[ ! -d "$directory" || -L "$directory" ]]; then
        printf 'Invalid rootfs mount target: %s\n' "$directory" >&2
        exit 1
    fi
done

# The namespace owns the mounts. Its PID 1 exiting also stops leftover package processes.
# Reset signal dispositions inherited from unshare so the namespace shell can trap them.
# shellcheck disable=SC2016 # Expand the arguments inside the namespace.
exec unshare --mount --propagation private --pid --fork --kill-child \
    -- env --default-signal=TERM,INT,HUP bash -euo pipefail -c '
    run_optional_chroot() {
        chroot "$rootfs" "$@" ||
            printf "Warning: chroot %s exited with status %s; continuing the build.\n" "$*" "$?" >&2
    }

    customize_rootfs() {
        rootfs=$1
        assets=$2
        install_jetpack=$3
        update_dependencies=$4

        python3 "$assets/ci_check_mounts.py" "$rootfs"
        mount --bind /sys "$rootfs/sys"
        mount --bind /dev "$rootfs/dev"
        mount --bind /dev/pts "$rootfs/dev/pts"
        mount -t proc -o nosuid,nodev,noexec proc "$rootfs/proc"

        architecture=$(uname -m)
        qemu="qemu-aarch64-static"
        if [[ "$architecture" != aarch64 ]]; then
            cp -- "/usr/bin/$qemu" "$rootfs/usr/bin/"
        fi
        cp -- "$assets/rootfs_magic.sh" "$rootfs/"
        mkdir -p -- "$rootfs/etc/apt/preferences.d"
        cp -- "$assets/99-seeed-freeze-jp.pref" "$rootfs/etc/apt/preferences.d/"
        package=bluetooth-auto-trust_1.1-1.deb
        cp -- "$assets/$package" "$rootfs/"

        run_optional_chroot dpkg -i "$package"
        if [[ "$install_jetpack" == 1 ]]; then
            run_optional_chroot /rootfs_magic.sh
        fi
        if [[ "$update_dependencies" == 1 ]]; then
            shopt -s nullglob
            module_dirs=("$rootfs"/lib/modules/*/)
            if (( ${#module_dirs[@]} != 1 )); then
                printf "Expected exactly one kernel modules directory under %s/lib/modules\n" "$rootfs" >&2
                exit 1
            fi
            module_dir=${module_dirs[0]%/}
            kernel_version=${module_dir##*/}
            printf "Current kernel version %s\n" "$kernel_version"
            chroot "$rootfs" depmod -a "$kernel_version"
        fi

        rm -- "$rootfs/rootfs_magic.sh" "$rootfs/$package"
        if [[ "$architecture" != aarch64 ]]; then
            rm -- "$rootfs/usr/bin/$qemu"
        fi
    }

    # Runner signals the process group. A trap interrupts wait even if chroot is blocked.
    trap "exit 143" TERM
    trap "exit 130" INT
    trap "exit 129" HUP
    customize_rootfs "$@" <&0 &
    wait "$!"
' bash "$rootfs" "$assets" "${INSTALL_NV_JP:-0}" "${UPDATE_DRV_DEPEND:-0}"
