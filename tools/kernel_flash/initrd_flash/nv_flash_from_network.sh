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

# This is a script to run tasks automatically in recovery mode
set -e

if [ -f /initrd_flash.cfg ]; then
	initrdflash_image_dir="${NFS_IMAGES_DIR}"
	instance=
	hostip=
	kernel_flash_script=
	source /initrd_flash.cfg
	if [[ "${hostip}" =~ : ]];then
		hostip="[${hostip}]"
	elif [ -z "${hostip}" ]; then
		hostip="[fc00:1:1:${instance}::1]"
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

	mount -o "${NFS_MOUNT_OPTIONS}" "${hostip}:${initrdflash_image_dir}" /mnt/
	"/mnt/${kernel_flash_script}" --no-reboot "${@}"
	sync;
	echo "Flash is successful"
	echo "Reboot device"

fi
