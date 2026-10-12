#!/bin/bash
# Deploy the ZED X J401 camera stack into the local rootfs/ and kernel/dtb/
# staging areas. Run with sudo from Linux_for_Tegra/ (the rootfs tree is
# owned by root after apply_binaries.sh):
#
#   sudo ./extra_scripts/zedx/deploy_zedx_j401.sh
#
# Deploys (from source/kernel_out build outputs and extra_scripts/zedx):
#   - kernel/dtb/tegra234-stereolabs-zedx-j401-overlay.dtbo
#   - rootfs/boot/tegra234-stereolabs-zedx-j401-overlay.dtbo
#   - rootfs .ko: sl_zedx / sl_max96712 / sl_max9295 / bmi088 (SPSC) +
#     bmi_spsc / capture-ivc / nvhost-vi5   (updates/ tree)
#   - ZED X userspace: ZEDX_Driver/ZEDX_Daemon/IMU_Daemon + services +
#     udev rule + argus timeout drop-in (same set as R36.4.4/J501)
#   - rootfs/usr/lib/aarch64-linux-gnu/{tegra,nvidia}/libnvisppg.so
#     (Stereolabs R36.4.3 ISP library fix, originals kept as .nv-bak)
#   - rootfs/var/nvidia/nvcam/settings/camera_overrides.isp
#   - depmod for the updated module set
set -euo pipefail

L4T="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$L4T"

KOUT=source/kernel_out/nvidia-oot
MODS=rootfs/usr/lib/modules/5.15.148-tegra/updates
KVER=5.15.148-tegra

echo "== ZED X J401 deployment =="

# --- dtbo (built by scripts/build_zedx_j401_dtbo.sh or the full build) ---
DTBO=kernel/dtb/tegra234-stereolabs-zedx-j401-overlay.dtbo
if [ ! -f "$DTBO" ]; then
	echo "ERROR: $DTBO missing. Build it first (overlay dtc or nvbuild)." >&2
	exit 1
fi
install -m 644 "$DTBO" rootfs/boot/tegra234-stereolabs-zedx-j401-overlay.dtbo

# --- base dtb for jetson-io (must be the only dtb with this model) ---
# Install with the stock "kernel_" prefix: the flash flow also creates
# kernel_<DTB_FILE> in /boot/dtb, and a plain-named copy would collide on
# the model string and crash jetson-io ("Multiple DTBs found").
# Adjust the SKU for your module: 0000=Orin Nano 8G, 0001=NX 8G,
# 0003=NX 16G, 0004=Orin Nano 4G
BOARDSKU=${BOARDSKU:-0000}
BASE_DTB="kernel/dtb/tegra234-j401-p3768-0000+p3767-${BOARDSKU}-recomputer-robo.dtb"
if [ -f "$BASE_DTB" ]; then
	install -D -m 644 "$BASE_DTB" \
		"rootfs/boot/dtb/kernel_$(basename "$BASE_DTB")"
else
	echo "WARN: $BASE_DTB not found; jetson-io will not find a base dtb." >&2
fi

# --- kernel modules ---
for m in \
	zedx/sl_zedx.ko \
	max96712/sl_max96712.ko \
	max9295/sl_max9295.ko ; do
	src="$KOUT/drivers/media/i2c/stereolabs/$m"
	dst="$MODS/drivers/media/i2c/stereolabs/$m"
	[ -f "$src" ] || { echo "ERROR: $src missing (build nvidia-oot first)" >&2; exit 1; }
	install -D -m 644 "$src" "$dst"
done
install -D -m 644 "$KOUT/drivers/bmi088/bmi088.ko" \
	"$MODS/drivers/bmi088/bmi088.ko"
install -D -m 644 "$KOUT/drivers/bmi088/bmi_spsc.ko" \
	"$MODS/drivers/bmi088/bmi_spsc.ko"
install -m 644 "$KOUT/drivers/platform/tegra/rtcpu/capture-ivc.ko" \
	"$MODS/drivers/platform/tegra/rtcpu/capture-ivc.ko"
install -m 644 "$KOUT/drivers/video/tegra/host/vi/nvhost-vi5.ko" \
	"$MODS/drivers/video/tegra/host/vi/nvhost-vi5.ko"

# --- ISP library fix (keep NVIDIA originals) ---
for d in tegra nvidia; do
	lib="rootfs/usr/lib/aarch64-linux-gnu/$d/libnvisppg.so"
	if [ -f "$lib" ] && [ ! -f "$lib.nv-bak" ]; then
		cp -a "$lib" "$lib.nv-bak"
	fi
	install -m 644 extra_scripts/zedx/libnvisppg.so "$lib"
done

# --- Argus ISP override ---
mkdir -p rootfs/var/nvidia/nvcam/settings
install -m 644 extra_scripts/zedx/camera_overrides.isp \
	rootfs/var/nvidia/nvcam/settings/camera_overrides.isp

# --- ZED X userspace support (same set as R36.4.4/J501) ---
install -m 0755 extra_scripts/zedx/ZEDX_Driver extra_scripts/zedx/ZEDX_Daemon \
	extra_scripts/zedx/IMU_Daemon rootfs/usr/sbin/
install -m 0644 extra_scripts/zedx/driver_zed_loader.service \
	extra_scripts/zedx/zed_x_daemon.service extra_scripts/zedx/IMU_Daemon.service \
	extra_scripts/zedx/bmi088-rebind.service rootfs/etc/systemd/system/
install -m 0644 extra_scripts/zedx/99-bmi-spsc.rules rootfs/etc/udev/rules.d/
mkdir -p rootfs/etc/systemd/system/nvargus-daemon.service.d
install -m 0644 extra_scripts/zedx/zedx-argus.conf \
	rootfs/etc/systemd/system/nvargus-daemon.service.d/zedx-argus.conf
systemctl --root=rootfs enable driver_zed_loader.service zed_x_daemon.service \
	IMU_Daemon.service bmi088-rebind.service

# --- depmod ---
depmod -b rootfs "$KVER"

echo "== done =="
echo "Next: apply the dtbo on the device (extlinux OVERLAYS or ZED SDK tool)."
