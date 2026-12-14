# SPDX-License-Identifier: GPL-2.0
# BMI088 IMU + SPSC (Sensor Processing and Sync Controller) modules
# Source: stereolabs/zedx-driver-bsp (bsp_master)

obj-m += bmi_spsc.o

# BMI088 driver with SPSC integration
bmi088-objs := bmi088_core.o
obj-m += bmi088.o

ccflags-y += -I$(src)/../../../out/nvidia-conftest/
