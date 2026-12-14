#!/bin/bash

# SPDX-FileCopyrightText: Copyright (c) 2025-2026 NVIDIA CORPORATION & AFFILIATES. All rights reserved.
# SPDX-License-Identifier: MIT
#
# Permission is hereby granted, free of charge, to any person obtaining a
# copy of this software and associated documentation files (the "Software"),
# to deal in the Software without restriction, including without limitation
# the rights to use, copy, modify, merge, publish, distribute, sublicense,
# and/or sell copies of the Software, and to permit persons to whom the
# Software is furnished to do so, subject to the following conditions:
#
# The above copyright notice and this permission notice shall be included in
# all copies or substantial portions of the Software.
#
# THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
# IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
# FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
# THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
# LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING
# FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
# DEALINGS IN THE SOFTWARE.

# The script is run on the target to flash the QSPI.

QSPI_IMAGE_NAME="/qspi.img"
SCRIPT_NAME="kernel_flash_qspi.sh"
qspi_size=0

function show_log() {
	echo "${1}" | tee /dev/kmsg
}

function wait_for_pid_done() {
	local PID="$1"
	local op="$2"
	local time=0

	while busybox kill -0 "${PID}" 2>/dev/null; do
		show_log "  Still ${op} QSPI (${time}) ..."
		sleep 3
		time=$((time + 3))
	done
}

function erase_qspi() {
	local MTD_DEVICE="$1"
	local ERASE_PID

	show_log "Erasing QSPI (${qspi_size}) using flash_erase ...."
	flash_erase "${MTD_DEVICE}" 0 0 &
	ERASE_PID=$!

	wait_for_pid_done "${ERASE_PID}" "erasing"

	wait "${ERASE_PID}"
	EXIT_STATUS=$?

	sync

	if [ $EXIT_STATUS -ne 0 ]; then
		show_log "Erasing QSPI failed with status $EXIT_STATUS"
	else
		show_log "Erasing QSPI done"
	fi

	return $EXIT_STATUS
}

function write_qspi() {
	local MTD_DEVICE="$1"
	local WRITE_PID

	# sha256sum output: <Hash> <Filename>
	src_hash=$(sha256sum ${QSPI_IMAGE_NAME} | awk '{print $1}')

	show_log "Write to QSPI: ......"
	show_log "write_hash = ${src_hash}"

	mtd_debug write "${MTD_DEVICE}" 0 "${qspi_size}" ${QSPI_IMAGE_NAME} &
	WRITE_PID=$!

	wait_for_pid_done "${WRITE_PID}" "writing to"

	wait "${WRITE_PID}"
	EXIT_STATUS=$?

	sync

	if [ $EXIT_STATUS -ne 0 ]; then
		show_log "Write to QSPI failed with status $EXIT_STATUS"
		return $EXIT_STATUS
	else
		show_log "Write to QSPI done"
	fi

	# verify the flashing by read back
	show_log "Verify QSPI ..."
	dd if="${MTD_DEVICE}" of=qspi_vf.img bs=4k conv=sync status=progress
	dst_hash=$(sha256sum qspi_vf.img | awk '{print $1}')
	show_log "Verify QSPI done"
	show_log "verify_hash = ${dst_hash}"

	if [ "${src_hash}" == "${dst_hash}" ]; then
		show_log "QSPI flash image verify pass"
		return 0
	else
		show_log "QSPI flash image verify failed"
		return 1
	fi
}

set +x
show_log "executing ${SCRIPT_NAME}"

mtd_debug info /dev/mtd0 | tee /dev/kmsg

qspi_size=$(mtd_debug info /dev/mtd0 | grep "mtd.size" | cut -d ' ' -f 3)

if ! erase_qspi /dev/mtd0; then
	show_log "Erasing QSPI failed, skip writing to QSPI"
else
	write_qspi /dev/mtd0
fi

show_log "QSPI flash done."
