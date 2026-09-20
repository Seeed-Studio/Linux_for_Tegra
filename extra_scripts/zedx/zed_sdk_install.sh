#!/bin/bash
# ============================================================================
# zed_sdk_install.sh — ZED SDK 用户态安装辅助脚本 (J501 Mini / JP7.2 / L4T39.2)
#
# 面向应用工程师: 模拟标准用户手动安装 ZED SDK 的完整流程
#   (前置条件: BSP 镜像已刷好 + jetson-io 已切换 ZED X 设备树并重启)
#
# 用法:
#   cd ~ && sudo ./zed_sdk_install.sh
#
# 步骤:
#   1. 安装 CUDA Toolkit 13.2 (ZED SDK 依赖, 约 5GB, 需要网络)
#   2. 运行 ZED SDK 5.4.1 官方安装器 (silent 模式)
#   3. 安装 Python API (pyzed) — 处理 Ubuntu 24.04 PEP668/numpy 坑
#   4. 安装 OpenCV (pip 版, 兼容 numpy 2.x)
#   5. (可选) 安装 TensorRT (NEURAL 深度模式, 约 8.5GB, --tensorrt 开启)
#   6. 运行 zed_sdk_test.py 验证
# ============================================================================
set -e

if [ "$(id -u)" != "0" ]; then
    echo "请用 sudo 运行: sudo ./zed_sdk_install.sh [--tensorrt]"; exit 1
fi

HOME_USER="seeed"
SDK_RUN="/home/$HOME_USER/ZED_SDK_Tegra_L4T39.2_v5.4.1.zstd.run"
PYZED_WHL="/home/$HOME_USER/pyzed-5.4-cp312-cp312-linux_aarch64.whl"
TENSORRT=0
[ "$1" = "--tensorrt" ] && TENSORRT=1

echo "=================================================================="
echo " ZED SDK 安装辅助 (J501 Mini / L4T R39.2.0 / ZED SDK 5.4.1)"
echo "=================================================================="

# ---- 0. 前置检查 ----
echo "[0/6] 前置检查..."
if ! ls /sys/class/video4linux/ | grep -q video 2>/dev/null; then
    echo "  !! 未发现 video 设备 — 请先运行 jetson-io 选择 ZED X 设备树并重启!"; exit 1
fi
if ! lsmod | grep -q sl_zedx; then
    echo "  !! sl_zedx 驱动未加载 — 请确认已切换 ZED X 设备树并重启!"; exit 1
fi
if ! ls /dev/spsc_bmi* >/dev/null 2>&1; then
    echo "  !! SPSC 设备不存在 — 尝试重载..."
    systemctl restart driver_zed_loader.service || modprobe bmi088
    sleep 3
    systemctl restart IMU_Daemon zed_x_daemon || true
fi
ls /dev/spsc_bmi* >/dev/null 2>&1 && echo "  SPSC 设备 OK" || { echo "  !! SPSC 仍缺失, 检查驱动/服务"; exit 1; }

# ---- 1. CUDA Toolkit ----
echo "[1/6] CUDA Toolkit 13.2 (约 5GB, 视网速 5-20 分钟)..."
if [ -x /usr/local/cuda/bin/nvcc ]; then
    echo "  已安装, 跳过"
else
    apt-get update -qq
    DEBIAN_FRONTEND=noninteractive apt-get install -y cuda-toolkit-13-2
    ln -sfn /usr/local/cuda-13.2 /usr/local/cuda
fi
/usr/local/cuda/bin/nvcc --version | tail -1

# ---- 2. ZED SDK ----
echo "[2/6] ZED SDK 5.4.1..."
if [ -d /usr/local/zed ] && [ -f /usr/local/zed/lib/libsl_zed.so ]; then
    echo "  已安装, 跳过"
else
    [ -f "$SDK_RUN" ] || { echo "  !! 缺少 $SDK_RUN (请从 stereolabs.com 下载)"; exit 1; }
    chmod +x "$SDK_RUN"
    sh "$SDK_RUN" silent 2>&1 | tail -3
    # 安装器会创建 zed 组, 确保用户在组里
    usermod -aG zed "$HOME_USER" || true
fi

# ---- 3. Python API (pyzed) ----
echo "[3/6] pyzed Python API (处理 PEP668 / numpy 冲突)..."
if ! python3 -m pip --version >/dev/null 2>&1; then
    echo "  python3-pip 未安装, 通过 apt 安装 (需要网络)..."
    apt-get update -qq
    DEBIAN_FRONTEND=noninteractive apt-get install -y python3-pip
fi
# libturbojpeg.so.0: pip 版 opencv (及 libsl_zed) 的运行时依赖, L4T rootfs 默认不带
if ! ldconfig -p 2>/dev/null | grep -q "libturbojpeg.so.0 "; then
    echo "  安装 libturbojpeg (opencv/libsl_zed 运行时依赖)..."
    apt-get update -qq
    DEBIAN_FRONTEND=noninteractive apt-get install -y libturbojpeg
fi
if python3 -c "import pyzed" 2>/dev/null; then
    echo "  已安装, 跳过"
else
    [ -f "$PYZED_WHL" ] || wget -q -O "$PYZED_WHL" \
        "https://download.stereolabs.com/zedsdk/5.4/whl/linux_aarch64/pyzed-5.4-cp312-cp312-linux_aarch64.whl"
    python3 -m pip install --break-system-packages --ignore-installed "$PYZED_WHL"
fi
python3 -c "import pyzed.sl as sl; print('  pyzed OK')"

# ---- 4. OpenCV ----
echo "[4/6] OpenCV (pip 版, 兼容 numpy2)..."
if python3 -c "import cv2" 2>/dev/null; then
    echo "  已安装, 跳过"
else
    apt-get remove -y python3-opencv 2>/dev/null || true
    python3 -m pip install --break-system-packages opencv-python
fi
python3 -c "import cv2, numpy; print(f'  cv2 {cv2.__version__} + numpy {numpy.__version__}')"

# ---- 5. TensorRT (可选) ----
if [ "$TENSORRT" = "1" ]; then
    echo "[5/6] TensorRT (约 8.5GB)..."
    apt-get install -y tensorrt
else
    echo "[5/6] TensorRT 跳过 (需要 NEURAL 深度模式时: sudo ./zed_sdk_install.sh --tensorrt)"
fi

# ---- 6. 验证 ----
echo "[6/6] 运行验证测试..."
echo ""
sudo -u "$HOME_USER" python3 /home/$HOME_USER/zed_sdk_test.py --frames 30 || true
echo ""
echo "=================================================================="
echo " 安装完成! 提示:"
echo "   · 重新登录使 zed 组生效(若提示权限问题)"
echo "   · ZED_Studio: /usr/local/zed/tools/ZED_Studio"
echo "   · 测试:   python3 ~/zed_sdk_test.py"
echo "   · 实时看画面: python3 ~/zed_sdk_viewer.py (或 --mode web 浏览器)"
echo "=================================================================="
