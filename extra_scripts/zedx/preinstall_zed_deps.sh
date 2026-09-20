#!/bin/bash
# ============================================================================
# preinstall_zed_deps.sh — 把 python3-pip + libturbojpeg 预装进 L4T rootfs
#
# 背景: L4T rootfs (Ubuntu 24.04) 默认不带 python3-pip 和 libturbojpeg,
#   而 ZED SDK 安装脚本需要它们:
#     - python3-pip   : pyzed / opencv 走 pip 安装
#     - libturbojpeg  : pip 版 opencv (linux_aarch64 wheel) 链接 libturbojpeg.so.0
#   设备联网时 zed_sdk_install.sh 会自愈; 本脚本把依赖直接烤进镜像,
#   重新打包 MFI 后出厂设备无需联网即可过步骤 3/4。
#   (CI 构建已由 extra_scripts/rootfs_magic.sh 覆盖, 本脚本用于本地打包)
#
# 用法 (root, 在 Linux_for_tegra 任意位置):
#   sudo ./extra_scripts/zedx/preinstall_zed_deps.sh              # 走 apt 代理(默认, CI 同款)
#   sudo ./extra_scripts/zedx/preinstall_zed_deps.sh direct       # 直连公网
#   sudo ./extra_scripts/zedx/preinstall_zed_deps.sh http://<ip>:<port>  # 自定义代理
#
# 流程: bind 挂载 /sys /dev /proc + qemu-aarch64-static → chroot apt 安装
#   (与 CI rootfs_magic.sh 同款) → 卸载并还原。幂等可重复运行。
# ============================================================================
set -euo pipefail

ZEDX_DIR="$(cd "$(dirname "$0")" && pwd)"
LFT_DIR="$(cd "$ZEDX_DIR/../.." && pwd)"
ROOTFS="$LFT_DIR/rootfs"
MODE="${1:-http://192.168.1.77:3142}"
QEMU=/usr/bin/qemu-aarch64-static

log() { echo -e "\e[1;32m[zed-deps]\e[0m $*"; }
warn() { echo -e "\e[1;33m[zed-deps]\e[0m $*" >&2; }

MOUNTED=0
cleanup() {
    set +e
    [ -f "$ROOTFS/etc/apt/apt.conf" ] && rm -f "$ROOTFS/etc/apt/apt.conf"
    # 还原 resolv.conf 软链 (指向 systemd-resolved stub, 设备首启自动重建)
    [ -f "$ROOTFS/etc/resolv.conf" ] && rm -f "$ROOTFS/etc/resolv.conf"
    ln -sfn /run/systemd/resolve/stub-resolv.conf "$ROOTFS/etc/resolv.conf"
    [ -f "$ROOTFS/usr/bin/qemu-aarch64-static" ] && rm -f "$ROOTFS/usr/bin/qemu-aarch64-static"
    if [ "$MOUNTED" = 1 ]; then
        umount "$ROOTFS/proc" "$ROOTFS/dev/pts" "$ROOTFS/dev" "$ROOTFS/sys" 2>/dev/null
    fi
}
trap cleanup EXIT

# ---- 0. 前置检查 ----
[ "$(id -u)" = "0" ] || { warn "请用 sudo 运行"; exit 1; }
[ -d "$ROOTFS" ] || { warn "找不到 rootfs: $ROOTFS"; exit 1; }
[ -f "$ROOTFS/etc/nv_tegra_release" ] || { warn "rootfs 未跑过 apply_binaries.sh?"; exit 1; }
[ -f "$QEMU" ] || { warn "缺少 $QEMU (sudo apt install qemu-user-static)"; exit 1; }

# 幂等: 已装则直接退出
if grep -q "^Package: python3-pip$" "$ROOTFS/var/lib/dpkg/status" 2>/dev/null \
   && grep -q "^Package: libturbojpeg$" "$ROOTFS/var/lib/dpkg/status" 2>/dev/null; then
    log "python3-pip 与 libturbojpeg 均已安装, 无需操作"; exit 0
fi

log "ROOTFS = $ROOTFS"
log "网络模式 = $MODE"

# ---- 1. 挂载 + qemu ----
mount --bind /sys  "$ROOTFS/sys"
mount --bind /dev  "$ROOTFS/dev"
mount --bind /dev/pts "$ROOTFS/dev/pts"
mount --bind /proc "$ROOTFS/proc"
MOUNTED=1
cp "$QEMU" "$ROOTFS/usr/bin/"
log "已挂载 /sys /dev /proc 并放入 qemu-aarch64-static"

# ---- 2. 网络: 代理或直连 ----
if [ "$MODE" = "direct" ]; then
    # 直连: 修复 chroot 内 DNS (镜像里的 resolv.conf 是指向 stub 的悬空软链)
    rm -f "$ROOTFS/etc/resolv.conf"
    NS=""
    for f in /run/systemd/resolve/resolv.conf /etc/resolv.conf; do
        if [ -f "$f" ] && grep -q "^nameserver" "$f" && ! grep -q "nameserver 127\." "$f"; then
            NS=$(grep "^nameserver" "$f" | head -2); break
        fi
    done
    [ -z "$NS" ] && NS="nameserver 8.8.8.8"
    echo "$NS" > "$ROOTFS/etc/resolv.conf"
    log "直连模式, resolv.conf = $(echo $NS | tr '\n' ' ')"
else
    # 代理: CI rootfs_magic.sh 同款 (ports.ubuntu.com 走 http, 经代理无需 DNS)
    echo "Acquire::http::Proxy \"$MODE\";" > "$ROOTFS/etc/apt/apt.conf"
    log "apt 代理 = $MODE"
fi

# ---- 3. chroot 安装 ----
log "chroot 内 apt-get update (NVIDIA https 源告警可忽略)..."
chroot "$ROOTFS" apt-get update || warn "apt-get update 返回非零, 继续 (ubuntu-ports 源可达即可)"
log "安装 python3-pip libturbojpeg..."
DEBIAN_FRONTEND=noninteractive chroot "$ROOTFS" apt-get install -y python3-pip libturbojpeg

# ---- 4. 校验 (qemu 还在, chroot 内验证) ----
log "================= 校验 ================="
chroot "$ROOTFS" python3 -m pip --version
chroot "$ROOTFS" ldconfig -p | grep libturbojpeg.so.0
grep -q "^Package: python3-pip$" "$ROOTFS/var/lib/dpkg/status" && \
grep -q "^Package: libturbojpeg$" "$ROOTFS/var/lib/dpkg/status" && \
    log "dpkg 状态注册 OK"

log "完成! 记得重新打包 MFI (rootfs 变更 → flash 时打包进 system.img)"
log "纯用户态变更, 无需重刷 initrd / depmod"
