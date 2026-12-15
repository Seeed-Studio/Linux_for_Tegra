#!/bin/bash
set -euo pipefail

workspace=$(realpath -e -- "${1:?expected the CI workspace directory}")
if [[ "$workspace" == / ]]; then
    printf 'Refusing to use / as the CI workspace\n' >&2
    exit 1
fi
check_mounts=$(dirname -- "$(realpath -e -- "$0")")/ci_check_mounts.py

# Freeze the inherited mount table before checking and deleting from the rootfs.
# shellcheck disable=SC2016 # Expand the arguments inside the namespace.
exec unshare --mount --propagation private -- bash -euo pipefail -c '
    rootfs=$1/rootfs
    if [[ -L "$rootfs" ]]; then
        printf "Refusing to clear a rootfs symlink: %s\n" "$rootfs" >&2
        exit 1
    fi
    python3 "$2" "$rootfs"
    mkdir -p -- "$rootfs"
    find "$rootfs" -xdev -mindepth 1 -delete
' bash "$workspace" "$check_mounts"
