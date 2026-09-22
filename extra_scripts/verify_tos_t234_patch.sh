#!/bin/bash
# Guard: assert bootloader/tos-optee_t234.img is the patched build
# (stmm_heap_size 750 -> 1024, fixes OP-TEE StMM heap exhaustion hang
#  after ~500 reboots on R35.5.0; see 0001-optee-stmm-heap-750to1024.patch)
# Run by CI before_script on every firmware job. Fails the pipeline if
# someone reverts the binary to the NVIDIA stock build.

EXPECTED_SHA256="b539db4eb3a36ad64029a1877ed26addd5b6541cbed5b7eb2b517d60fd84b5c7"
STOCK_SHA256="2ae3635a7dc6e85384f712246bae629fbaa356f7cee9e087d565a8eeff0916c3"
TARGET="bootloader/tos-optee_t234.img"

if [ ! -f "${TARGET}" ]; then
    echo "FATAL: ${TARGET} not found"
    exit 1
fi

ACTUAL=$(sha256sum "${TARGET}" | awk '{print $1}')
if [ "${ACTUAL}" = "${EXPECTED_SHA256}" ]; then
    echo "OK: tos-optee_t234.img is the patched build (StMM heap 1024 pages)"
    exit 0
fi

echo "FATAL: ${TARGET} does not match the patched build!"
echo "  expected (patched): ${EXPECTED_SHA256}"
if [ "${ACTUAL}" = "${STOCK_SHA256}" ]; then
    echo "  detected: NVIDIA STOCK build (vulnerable to OP-TEE StMM hang after ~500 reboots)"
else
    echo "  detected: ${ACTUAL} (unknown build)"
fi
echo "Remediation: rebuild per extra_scripts/0001-optee-stmm-heap-750to1024.patch"
exit 1
