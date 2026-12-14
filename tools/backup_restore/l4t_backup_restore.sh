#!/bin/bash

# SPDX-FileCopyrightText: Copyright (c) 2021-2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
# SPDX-License-Identifier: BSD-3-Clause
#
# Redistribution and use in source and binary forms, with or without
# modification, are permitted provided that the following conditions are met:
#
# 1. Redistributions of source code must retain the above copyright notice, this
# list of conditions and the following disclaimer.
#
# 2. Redistributions in binary form must reproduce the above copyright notice,
# this list of conditions and the following disclaimer in the documentation
# and/or other materials provided with the distribution.
#
# 3. Neither the name of the copyright holder nor the names of its
# contributors may be used to endorse or promote products derived from
# this software without specific prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
# AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
# IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
# DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
# FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
# DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
# SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
# CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
# OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
# OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
#
# Contributor License Agreement (CLA):
# https://github.com/NVIDIA/DALI_extra/blob/main/NVIDIA_CLA_v1.0.1.docx

set -e

L4T_BACKUP_RESTORE_DIR="$(cd "$(dirname "${0}")" && pwd)"
L4T_TOOLS_DIR="${L4T_BACKUP_RESTORE_DIR%/*}"
L4T_INITRD_FLASH_DIR="${L4T_TOOLS_DIR}/kernel_flash"
INITRD_FLASH_SCRIPT="${L4T_INITRD_FLASH_DIR}/l4t_initrd_flash.sh"
LINUX_BASE_DIR="${L4T_TOOLS_DIR%/*}"
#This variable is used in the l4t_backup_restore.func file
#shellcheck disable=SC2034
BOOTLOADER_DIR="${LINUX_BASE_DIR}/bootloader"
nargs=$#;
target_board=${!nargs};
BACKUP=
CONVERT=
SSH_OPT=(-q -oServerAliveInterval=15 -oServerAliveCountMax=3 -oStrictHostKeyChecking=no -oUserKnownHostsFile=/dev/null)
RAW_IMAGE=
NO_ZERO_FILL=""
network=usb0

source "${L4T_BACKUP_RESTORE_DIR}"/l4t_backup_restore.func

usage() {
	echo "Usage: $(basename "${0}") -b [ -e <devname> ] <board-name> "
	echo "       $(basename "${0}") -c [ -e <devname> ] <board-name> "
	echo "       $(basename "${0}") -r <board-name> "
	cat <<EOT

	This script creates a backup image of a Jetson device, restores a Jetson
	device using a backup image, or converts an existing backup image for
	initrd flash / massflash.

	Backup and restore run on the target in initramfs (device in recovery mode).
	Convert (-c) runs on the host only and uses images in
	${L4T_BACKUP_RESTORE_DIR}/images.

	Options:
		<board-name>                 Indicate which board to use.
		-u <PKC key file>            PKC key used for odm fused board.
		-v <SBK key file>            SBK key used for encryptions
		-h | --help : Display this message
		-e : Specify the device for backup. Separate multiple devices with ":".
		-b : Generate the backup image and store it in ${L4T_BACKUP_RESTORE_DIR}/images
		-c : Convert an existing backup image for massflash / initrd flash.
		     Does not access the device. Does not support multiple external storage devices.
		-r : Restore the backup image from ${L4T_BACKUP_RESTORE_DIR}/images
		--raw-image ---------------- Specify the path of the raw disk image to be restored into storage device.
		--network <netargs> -------- Specifying the network protocol to use. <netargs> can be "usb0" to backup through the USB Flashing cable
		                             or "eth0:<target-ip>/<subnet>:<host-ip>[:<gateway>]" to backup through the LAN cable. For examples,
		                               --network usb0
		                               --network eth0:192.168.0.17/24:192.168.0.21
		                               --network eth0:192.168.0.17/24:192.168.1.2:192.168.0.1
		--no-zero-fill -------------- Do not zero fill the device before restoring. This option makes the restore process faster.
EOT
	exit 0
}

device_to_backup=

while getopts "be:rhcu:v:-:" arg; do
	case $arg in
	h) usage;;
	b) BACKUP=1;;
	c) CONVERT=1;;
	e) device_to_backup=${OPTARG}; ;;
	r) BACKUP=0;;
	u) KEY_FILE=${OPTARG}; ;;
	v) SBK_KEY=${OPTARG}; ;;
	-) case ${OPTARG} in
		no-zero-fill) NO_ZERO_FILL=1; ;;
		raw-image)
			RAW_IMAGE="${!OPTIND}";
			OPTIND=$((OPTIND + 1)); ;;
		network)
			network="${!OPTIND}";
			OPTIND=$((OPTIND + 1)); ;;
		*) usage; ;;
		esac ;;
	*) usage; ;;
	esac
done

cmd=()
if [ -n "${KEY_FILE}" ] && [ -f "${KEY_FILE}" ]; then
	cmd+=("-u" "${KEY_FILE}")
fi

if [ -n "${SBK_KEY}" ] && [ -f "${SBK_KEY}" ]; then
	cmd+=("-v" "${SBK_KEY}")
fi

if [ -n "${CONVERT}" ] && [ "${BACKUP}" = 0 ]; then
	echo "Error: -c cannot be used with -r"
	exit 1
fi

# Convert only: host-side, no initrd flash or target access.
if [ -n "${CONVERT}" ] && [ -z "${BACKUP}" ]; then
	_UNIFIED_FLASH=$(LDK_DIR=${LINUX_BASE_DIR}; source "${LDK_DIR}/${target_board}.conf" > /dev/null; echo "${_UNIFIED_FLASH}")
	UNIFIED_FLASH="${UNIFIED_FLASH:-"${_UNIFIED_FLASH}"}"
	if [ -n "${KEY_FILE}" ] && [ ! -f "${KEY_FILE}" ]; then
		echo "Error: PKC key file ${KEY_FILE} is not found"
		exit 1
	fi
	if [ -n "${SBK_KEY}" ] && [ ! -f "${SBK_KEY}" ]; then
		echo "Error: SBK key file ${SBK_KEY} is not found"
		exit 1
	fi
	run_backup_image_convert "${target_board}" "${device_to_backup}" "${KEY_FILE}" "${SBK_KEY}"
	echo "Operation finishes."
	exit 0
fi

if [ -z "${BACKUP}" ]; then
	echo "Invalid operation"
	usage
fi

_UNIFIED_FLASH=$(LDK_DIR=${LINUX_BASE_DIR}; source "${LDK_DIR}/${target_board}.conf" > /dev/null; echo "${_UNIFIED_FLASH}")
UNIFIED_FLASH="${UNIFIED_FLASH:-"${_UNIFIED_FLASH}"}"

trap clean_up_network_flash EXIT

clean_up_network_flash()
{
	if [ -f /etc/exports ]; then
		sed -i -e '/^# Entry added by NVIDIA initrd flash tool/,+1d' /etc/exports
	fi
	if command -v exportfs &> /dev/null; then
		exportfs -ra
	fi
}

source "${L4T_INITRD_FLASH_DIR}"/l4t_kernel_flash_vars.func
source "${L4T_INITRD_FLASH_DIR}"/l4t_network_flash.func

run_command_on_target()
{
	echo "Run command: ${1} on root@${targetip}"
	sshpass -p root ssh "${SSH_OPT[@]}"  "root@${targetip}" "$1";
}

# Use network mounted directory for backup and restore
if [[ -n ${device_to_backup} ]]; then
	backup_restore_args="-e ${device_to_backup} -n "
else
	backup_restore_args="-n "
fi

# Use raw disk image to restore
# Enable nfs for the folder including the raw disk images and
# then copy the required scripts into this folder
if [ -n "${RAW_IMAGE}" ]; then
	if [ ! -f "${RAW_IMAGE}" ]; then
		echo "Error: the specified raw disk image ${RAW_IMAGE} is not found"
		exit 1
	fi
	# Get the absolute path of the directory including raw disk image
	nfs_folder="${L4T_BACKUP_RESTORE_DIR}/raw_image"
	rm -rf "${nfs_folder}"
	mkdir -p "${nfs_folder}"
	cp "${L4T_BACKUP_RESTORE_DIR}"/l4t_backup_restore.func "${nfs_folder}"/
	cp "${L4T_BACKUP_RESTORE_DIR}/${L4T_BACKUP_PARTITIONS_SCRIPT}" "${nfs_folder}"/
	cp "${L4T_BACKUP_RESTORE_DIR}/${L4T_RESTORE_PARTITIONS_SCRIPT}" "${nfs_folder}"/
	raw_image_name="${RAW_IMAGE##*/}"
	ln "${RAW_IMAGE}" "${nfs_folder}/${raw_image_name}"
	backup_restore_args+="--raw-image /mnt/${raw_image_name} "
else
	nfs_folder="${L4T_BACKUP_RESTORE_DIR}"
fi

"${INITRD_FLASH_SCRIPT}" --initrd --boot-rootfs --showlogs "${cmd[@]}" --network "${network}" "${target_board}" internal
enable_nfs_for_folder "${nfs_folder}" "${network}"
IFS=':' read -r -a arr <<< "${network}"
if [[ "${network}" == eth0* ]]; then
	targetip="${arr[1]%%/*}"
	hostip="${arr[2]}"
else
	targetip="fc00:1:1::2"
	hostip="[fc00:1:1::1]"
fi
# IPv6 literals (and bracketed forms) contain ':'; IPv4 does not.
if [[ "${hostip}" == *:* ]]; then
	nfs_proto="tcp6"
else
	nfs_proto="tcp"
fi
# NFS mount options:
# vers=3       - force NFSv3 (compatible with initrd / no idmapd)
# proto=...    - tcp for IPv4, tcp6 for IPv6 transport
# hard         - retry indefinitely if the NFS server is unavailable
# nolock       - disable NLM locking (initrd has no lockd)
# timeo=600    - RPC timeout in deciseconds (60s)
# retrans=2    - retransmissions before a major timeout
NFS_MOUNT_OPTIONS="vers=3,proto=${nfs_proto},hard,nolock,timeo=600,retrans=2"

if [ "${BACKUP}" = 1 ]; then
	run_command_on_target "
ln -s /proc/self/fd /dev/fd && \
mount -o ${NFS_MOUNT_OPTIONS} ${hostip}:${nfs_folder} /mnt && \
/mnt/${L4T_BACKUP_PARTITIONS_SCRIPT} ${backup_restore_args} && \
echo Backup image is stored in ${L4T_BACKUP_RESTORE_DIR}/images
"
	save_backup_ecid "${L4T_BACKUP_RESTORE_DIR}/images"
	if [ -n "${CONVERT}" ]; then
		run_backup_image_convert "${target_board}" "${device_to_backup}" "${KEY_FILE}" "${SBK_KEY}"
	fi
else
	if [ -n "${NO_ZERO_FILL}" ]; then
		backup_restore_args+="--no-zero-fill "
	fi
	run_command_on_target "
ln -s /proc/self/fd /dev/fd && \
mount -o ${NFS_MOUNT_OPTIONS} ${hostip}:${nfs_folder} /mnt && \
/mnt/${L4T_RESTORE_PARTITIONS_SCRIPT} ${backup_restore_args}
"
fi

echo "Operation finishes. You can manually reset the device"
