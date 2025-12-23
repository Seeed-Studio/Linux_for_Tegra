#!/bin/bash

cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0000-j501x-0000.dtb  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0004-j501x-0000.dtb ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0005-j501x-0000.dtb  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-j501x-overlay.dtbo  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0000-j501x-0000-gmsl.dtb  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0004-j501x-0000-gmsl.dtb ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-p3701-0005-j501x-0000-gmsl.dtb  ../kernel/dtb/

cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-j401-p3767-0000-recomputer-rugged.dtb  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-j401-p3767-0001-recomputer-rugged.dtb  ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-j401-p3767-0003-recomputer-rugged.dtb ../kernel/dtb/
cp   ./kernel/kernel-5.10/arch/arm64/boot/dts/nvidia/tegra234-j401-p3767-0004-recomputer-rugged.dtb  ../kernel/dtb/



cp  ./kernel/kernel-5.10/arch/arm64/boot/Image ../kernel/Image
