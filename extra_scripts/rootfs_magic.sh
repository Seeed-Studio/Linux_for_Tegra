#!/bin/bash
set -ex
 
echo 'Acquire::http::Proxy "http://192.168.1.77:3142";' >> /etc/apt/apt.conf

apt-get update
apt install -y nvidia-jetpack
apt install -y pulseaudio-module-bluetooth
# ZED SDK 安装脚本需要 pip + libturbojpeg (pyzed / pip opencv 依赖)
apt install -y python3-pip libturbojpeg
systemctl disable nvgetty.service || true # no nvgetty in R39 rootfs, kept for older BSPs
apt-get clean
rm /etc/apt/apt.conf

cat > /etc/apt/apt.conf.d/99disable-auto-updates << EOF
APT::Periodic::Update-Package-Lists "0";
APT::Periodic::Download-Upgradeable-Packages "0";
APT::Periodic::AutocleanInterval "0";
APT::Periodic::Unattended-Upgrade "0";
EOF
sudo apt-get remove --purge -y update-manager update-notifier
sudo apt-mark hold nvidia-l4t-display-kernel nvidia-l4t-kernel nvidia-l4t-kernel-dtbs nvidia-l4t-kernel-headers nvidia-l4t-kernel-oot-headers nvidia-l4t-kernel-oot-modules nvidia-l4t-initrd
/usr/sbin/setcap cap_net_raw+ep /usr/bin/ping
/usr/sbin/getcap -v /usr/bin/ping | grep -Fx '/usr/bin/ping cap_net_raw=ep'

cat > /etc/modprobe.d/00-seeed-intel-btusb.conf << 'EOF'
install btusb \
    /sbin/modprobe -q rtk_btusb 2>/dev/null || true; \
    /sbin/modprobe --ignore-install btusb $CMDLINE_OPTS
EOF
