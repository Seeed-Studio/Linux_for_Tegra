#!/bin/bash
# ============================================================================
# deploy_zed_rootfs.sh — 把 ZED SDK 安装脚本与运行所需服务/配置预装进 rootfs
#
# 在刷机(打包 MFI / l4t_initrd_flash)之前运行, 让镜像开箱即带:
#   1. systemd 服务:  driver_zed_loader / zed_x_daemon / IMU_Daemon (开机自启)
#   2. 守护进程二进制: /usr/sbin/{ZEDX_Driver, ZEDX_Daemon, IMU_Daemon}
#   3. udev 规则:     /etc/udev/rules.d/99-bmi-spsc.rules (SPSC IMU 节点 0666)
#   4. ISP 文件:      zedx_ar0234.nito + nvargus-daemon drop-in (幂等同步)
#                     T264 (Thor J6014/J6015): NVIDIA stock ar0234.nito
#                     T234 (J501/J501X):       Stereolabs zedx_ar0234.nito
#   5. /home/seeed 预置 ZED SDK 离线安装材料:
#        zed_sdk_install.sh / zed_sdk_test.py / zed_sdk_viewer.py / pyzed wheel
#        ZED_SDK_Tegra_L4T39.2_v5.4.1.zstd.run (88MB, 来自 stash 目录, 不入 git)
#
# 用法 (在 Linux_for_Tegra 任意位置):
#   sudo ./extra_scripts/zedx/deploy_zed_rootfs.sh [STASH_DIR] [--soc t264|t234]
#
#   STASH_DIR 默认 /home/seeed/workspace/zedx_deploy_stash, 只为提供 SDK .run;
#   其余小文件全部来自 extra_scripts/zedx/ (git 跟踪, 可追溯)。
#   --soc t264: 安装 NVIDIA stock ar0234.nito drop-in (J6014/J6015);
#   --soc t234 或不指定: 保持 Stereolabs zedx_ar0234.nito (J501/J501X)。
#   也可通过环境变量 SOC=t264 指定 (与 .gitlab-ci.yml 一致)。
#
# 幂等: 重复运行安全, 只覆盖同路径文件, 不做其他改动。
# 注意: 仅添加用户态文件, 不涉及内核/模块, 无需重刷 initrd。
# ============================================================================
set -euo pipefail

ZEDX_DIR="$(cd "$(dirname "$0")" && pwd)"          # extra_scripts/zedx
LFT_DIR="$(cd "$ZEDX_DIR/../.." && pwd)"           # Linux_for_Tegra 根目录
ROOTFS="$LFT_DIR/rootfs"

log() { echo -e "\e[1;32m[deploy-zed]\e[0m $*"; }
warn() { echo -e "\e[1;33m[deploy-zed]\e[0m $*" >&2; }

SOC_TARGET="${SOC:-}"
STASH_DIR=""
while [ $# -gt 0 ]; do
    case "$1" in
        --soc)   SOC_TARGET="${2:-}"; shift; shift || true ;;
        --soc=*) SOC_TARGET="${1#*=}"; shift ;;
        -h|--help) sed -n '2,27p' "$0"; exit 0 ;;
        *)       STASH_DIR="$1"; shift ;;
    esac
done
STASH_DIR="${STASH_DIR:-/home/seeed/workspace/zedx_deploy_stash}"
case "$SOC_TARGET" in
    ""|t234|t264) ;;
    *) warn "无效的 --soc '$SOC_TARGET' (只支持 t264 / t234)"; exit 1 ;;
esac
SDK_RUN="ZED_SDK_Tegra_L4T39.2_v5.4.1.zstd.run"
USER_HOME_UID=1000   # 设备上首个创建的用户(seeed)通常为 UID 1000

# ---- 0. 前置检查 ----
[ "$(id -u)" = "0" ] || { warn "请用 sudo 运行: sudo $0 [STASH_DIR]"; exit 1; }
[ -d "$ROOTFS" ] || { warn "找不到 rootfs: $ROOTFS"; exit 1; }
for f in driver_zed_loader.service zed_x_daemon.service IMU_Daemon.service \
         99-bmi-spsc.rules ZEDX_Driver ZEDX_Daemon IMU_Daemon \
         zedx-nito.conf zedx_ar0234.nito \
         zed_sdk_install.sh zed_sdk_test.py zed_sdk_viewer.py; do
    [ -f "$ZEDX_DIR/$f" ] || { warn "缺少 $ZEDX_DIR/$f"; exit 1; }
done
if [ "$SOC_TARGET" = "t264" ]; then
    [ -f "$ZEDX_DIR/zedx-nito-t264.conf" ] || { warn "缺少 $ZEDX_DIR/zedx-nito-t264.conf"; exit 1; }
    [ -f "$ROOTFS/var/nvidia/nvcam/settings/ar0234.nito" ] \
        || { warn "T264 需要 NVIDIA stock ar0234.nito: $ROOTFS/var/nvidia/nvcam/settings/ar0234.nito 不存在"; exit 1; }
fi
# 二进制架构校验 (必须是 aarch64, 防止误放 x86 文件)
for bin in ZEDX_Driver ZEDX_Daemon IMU_Daemon; do
    file -b "$ZEDX_DIR/$bin" | grep -q "aarch64" \
        || { warn "$ZEDX_DIR/$bin 不是 aarch64 ELF!"; exit 1; }
done

log "ROOTFS   = $ROOTFS"
log "STASH    = $STASH_DIR"
log "ZEDX_DIR = $ZEDX_DIR"
log "SOC      = ${SOC_TARGET:-<unset: Stereolabs NITO>}"

# ---- 1. systemd 服务 ----
for svc in driver_zed_loader.service zed_x_daemon.service IMU_Daemon.service; do
    install -m 0644 -o root -g root "$ZEDX_DIR/$svc" "$ROOTFS/etc/systemd/system/$svc"
done
log "服务   -> rootfs/etc/systemd/system/{driver_zed_loader,zed_x_daemon,IMU_Daemon}.service"

# ---- 2. 守护进程二进制 ----
for bin in ZEDX_Driver ZEDX_Daemon IMU_Daemon; do
    install -m 0755 -o root -g root "$ZEDX_DIR/$bin" "$ROOTFS/usr/sbin/$bin"
done
log "二进制 -> rootfs/usr/sbin/{ZEDX_Driver,ZEDX_Daemon,IMU_Daemon}"

# ---- 3. udev 规则 ----
install -m 0644 -o root -g root "$ZEDX_DIR/99-bmi-spsc.rules" \
    "$ROOTFS/etc/udev/rules.d/99-bmi-spsc.rules"
log "udev   -> rootfs/etc/udev/rules.d/99-bmi-spsc.rules (spsc_bmi* 节点 MODE=0666)"

# ---- 4. ISP: NITO + nvargus-daemon drop-in (幂等同步) ----
install -d -o root -g root "$ROOTFS/var/nvidia/nvcam/settings"
install -m 0644 -o root -g root "$ZEDX_DIR/zedx_ar0234.nito" \
    "$ROOTFS/var/nvidia/nvcam/settings/zedx_ar0234.nito"
install -d -o root -g root "$ROOTFS/etc/systemd/system/nvargus-daemon.service.d"
if [ "$SOC_TARGET" = "t264" ]; then
    install -m 0644 -o root -g root "$ZEDX_DIR/zedx-nito-t264.conf" \
        "$ROOTFS/etc/systemd/system/nvargus-daemon.service.d/zedx-nito.conf"
    log "ISP    -> zedx_ar0234.nito + NVIDIA stock ar0234.nito (T264 workaround)"
else
    install -m 0644 -o root -g root "$ZEDX_DIR/zedx-nito.conf" \
        "$ROOTFS/etc/systemd/system/nvargus-daemon.service.d/zedx-nito.conf"
    log "ISP    -> zedx_ar0234.nito + nvargus-daemon.service.d/zedx-nito.conf (Stereolabs NITO)"
fi

# ---- 5. 离线启用服务 (multi-user.target) ----
if systemctl --root="$ROOTFS" enable \
        driver_zed_loader.service zed_x_daemon.service IMU_Daemon.service 2>/dev/null; then
    log "已启用 3 个服务 (systemctl --root)"
else
    warn "systemctl --root 不可用, 手动创建 wants 软链接"
    install -d "$ROOTFS/etc/systemd/system/multi-user.target.wants"
    for svc in driver_zed_loader.service zed_x_daemon.service IMU_Daemon.service; do
        ln -sfn "../$svc" "$ROOTFS/etc/systemd/system/multi-user.target.wants/$svc"
    done
    log "已启用 3 个服务 (手动软链接)"
fi

# ---- 6. /home/seeed 预置 ZED SDK 离线安装材料 ----
install -d -m 0755 "$ROOTFS/home/seeed"
for f in zed_sdk_install.sh zed_sdk_test.py zed_sdk_viewer.py; do
    install -m 0755 "$ZEDX_DIR/$f" "$ROOTFS/home/seeed/$f"
done
if [ -f "$ZEDX_DIR/pyzed-5.4-cp312-cp312-linux_aarch64.whl" ]; then
    install -m 0644 "$ZEDX_DIR/pyzed-5.4-cp312-cp312-linux_aarch64.whl" \
        "$ROOTFS/home/seeed/pyzed-5.4-cp312-cp312-linux_aarch64.whl"
fi
if [ -f "$STASH_DIR/$SDK_RUN" ]; then
    install -m 0644 "$STASH_DIR/$SDK_RUN" "$ROOTFS/home/seeed/$SDK_RUN"
    log "SDK    -> rootfs/home/seeed/$SDK_RUN (来自 stash)"
else
    warn "未找到 $STASH_DIR/$SDK_RUN — 跳过; 刷机后需自行下载到 /home/seeed/"
fi
chown -R "$USER_HOME_UID:$USER_HOME_UID" "$ROOTFS/home/seeed"
log "脚本   -> rootfs/home/seeed/{zed_sdk_install.sh,zed_sdk_test.py,zed_sdk_viewer.py,pyzed-*.whl}"

# ---- 7. 校验 ----
echo
log "================= 校验 ================="
ls -l "$ROOTFS/usr/sbin/ZEDX_Driver" "$ROOTFS/usr/sbin/ZEDX_Daemon" "$ROOTFS/usr/sbin/IMU_Daemon"
ls -l "$ROOTFS/etc/systemd/system/"{driver_zed_loader,zed_x_daemon,IMU_Daemon}.service \
      "$ROOTFS/etc/udev/rules.d/99-bmi-spsc.rules" 2>/dev/null || true
echo
log "--- multi-user.target.wants 软链接 ---"
ls -l "$ROOTFS/etc/systemd/system/multi-user.target.wants/" | grep -E "zed|IMU|driver" || true
if command -v systemctl >/dev/null; then
    systemctl --root="$ROOTFS" is-enabled \
        driver_zed_loader.service zed_x_daemon.service IMU_Daemon.service || true
fi
echo
ls -lh "$ROOTFS/home/seeed/"
echo
log "完成! 后续步骤:"
log "  1) 重新打包 MFI (或直接刷机): rootfs 变更会在 flash 时打包进 system.img"
log "  2) 刷机后: 首次开机会出现用户创建向导 — 用户名请填 seeed (UID 1000,"
log "     与预置的 /home/seeed 属主一致); 之后 sudo ~/zed_sdk_install.sh 即可离线安装"
log "  3) 本脚本只加用户态文件, 未动内核/模块, 无需重刷 initrd"
