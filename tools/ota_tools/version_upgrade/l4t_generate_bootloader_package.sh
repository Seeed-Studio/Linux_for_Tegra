#!/usr/bin/env bash
# Generate Seeed carrier-specific bootloader BUP, UEFI Capsule, and Debian package.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
L4T_DIR="$(cd "${SCRIPT_DIR}/../../.." && pwd)"
SPEC_FILE="${SCRIPT_DIR}/ota_board_specs.conf"
BUP_TOOL="${SCRIPT_DIR}/nv_ota_bup_utils.py"
OUTPUT_ROOT="${L4T_DIR}/ota_bootloader_packages"
BOARD=""
ALL_BOARDS=0
DEBUG=0
KEEP_GENERATED_MB2=0
RELEASE="recomputer$(date +%Y%m%d)"
PKC_KEY=""
SBK_KEY=""
USER_KEY=""
SIGNER_PRIVATE_CERT="${L4T_DIR}/generate_capsule/Pkcs7Sign/TestCert.pem"
OTHER_PUBLIC_CERT="${L4T_DIR}/generate_capsule/Pkcs7Sign/TestSub.pub.pem"
TRUSTED_PUBLIC_CERT="${L4T_DIR}/generate_capsule/Pkcs7Sign/TestRoot.pub.pem"
CURRENT_WORK=""

log() {
    printf '\n==> %s\n' "$*"
}

die() {
    echo "ERROR: $*" >&2
    exit 1
}

usage() {
    cat <<EOF
Usage:
  $0 --board <carrier.conf-name> [options]
  $0 --all [options]
  $0 --list-boards
  $0 --check-ci

Options:
  --board BOARD              Build one carrier, without the .conf suffix
  --all                      Build every carrier in ota_board_specs.conf
  --output-dir DIR           Default: ${OUTPUT_ROOT}
  --release STRING           Debian revision; default: ${RELEASE}
  --keep-generated-mb2       Keep locally signed MB2 (requires real-board validation)
  --debug                    Keep NVIDIA and packaging intermediate files
  --pkc-key FILE             PKC key passed to NVIDIA's BUP generator
  --sbk-key FILE             SBK key passed to NVIDIA's BUP generator
  --user-key FILE            User encryption key passed through flash.sh
  --signer-private-cert FILE Capsule signer private certificate/key
  --other-public-cert FILE   Capsule additional public certificate
  --trusted-public-cert FILE Capsule trusted public certificate
  --list-boards              List supported carriers and module SKUs
  --check-ci                 Compare the specification matrix with .gitlab-ci.yml
  -h, --help                 Show this help
EOF
}

cleanup() {
    if [[ -n "${CURRENT_WORK}" && -d "${CURRENT_WORK}" && "${DEBUG}" -eq 0 ]]; then
        rm -rf -- "${CURRENT_WORK}"
    fi
}
trap cleanup EXIT

while [[ $# -gt 0 ]]; do
    case "$1" in
        --board) BOARD="$2"; shift 2 ;;
        --all) ALL_BOARDS=1; shift ;;
        --output-dir) OUTPUT_ROOT="$(realpath -m "$2")"; shift 2 ;;
        --release) RELEASE="$2"; shift 2 ;;
        --keep-generated-mb2) KEEP_GENERATED_MB2=1; shift ;;
        --debug) DEBUG=1; shift ;;
        --pkc-key) PKC_KEY="$(realpath "$2")"; shift 2 ;;
        --sbk-key) SBK_KEY="$(realpath "$2")"; shift 2 ;;
        --user-key) USER_KEY="$(realpath "$2")"; shift 2 ;;
        --signer-private-cert) SIGNER_PRIVATE_CERT="$(realpath "$2")"; shift 2 ;;
        --other-public-cert) OTHER_PUBLIC_CERT="$(realpath "$2")"; shift 2 ;;
        --trusted-public-cert) TRUSTED_PUBLIC_CERT="$(realpath "$2")"; shift 2 ;;
        --list-boards)
            exec python3 "${BUP_TOOL}" list-boards --spec "${SPEC_FILE}"
            ;;
        --check-ci)
            exec python3 "${BUP_TOOL}" check-ci --spec "${SPEC_FILE}" \
                --ci "${L4T_DIR}/.gitlab-ci.yml"
            ;;
        -h|--help) usage; exit 0 ;;
        *) usage >&2; die "Unknown option: $1" ;;
    esac
done

[[ "${RELEASE}" =~ ^[0-9A-Za-z.+~:-]+$ ]] || die "Invalid Debian revision: ${RELEASE}"
for tool in python3 dpkg-deb openssl sha256sum; do
    command -v "${tool}" >/dev/null || die "Missing required tool: ${tool}"
done
[[ -f "${SPEC_FILE}" && -f "${BUP_TOOL}" ]] || die "OTA tool files are incomplete"

mapfile -t SUPPORTED_BOARDS < <(python3 "${BUP_TOOL}" list-boards \
    --spec "${SPEC_FILE}" --names-only)
if [[ "${ALL_BOARDS}" -eq 1 ]]; then
    [[ -z "${BOARD}" ]] || die "--all and --board are mutually exclusive"
    BUILD_BOARDS=("${SUPPORTED_BOARDS[@]}")
else
    [[ -n "${BOARD}" ]] || { usage >&2; exit 1; }
    BUILD_BOARDS=("${BOARD}")
fi

board_info() {
    local board="$1"
    EXTRA_DTBO_SOURCE=""
    ADDITIONAL_DTB_OVERLAY=""
    case "${board}" in
        recomputer-orin-industrial)
            EXTRA_DTBO_SOURCE="${L4T_DIR}/extra_scripts/recomputer_industrial/orin-nx-seeed-industry.dtbo"
            ;;
        reserver-orin-industrial)
            EXTRA_DTBO_SOURCE="${L4T_DIR}/extra_scripts/reserver_industrial/orin-nx-seeed-reserver.dtbo"
            ;;
        recomputer-orin-j40mini)
            EXTRA_DTBO_SOURCE="${L4T_DIR}/extra_scripts/recomputer_mini/orin-seeed-j40mini.dtbo"
            ;;
    esac
    case "${board}" in
        recomputer-xavier-nx-devkit|recomputer-xavier-nx-industrial)
            ADDITIONAL_DTB_OVERLAY="BootOrderNvme.dtbo"
            [[ "${board}" != "recomputer-xavier-nx-industrial" ]] || \
                EXTRA_DTBO_SOURCE="${L4T_DIR}/extra_scripts/recomputer_industrial/xavier-nx-seeed-industry.dtbo"
            SOC="t19x"
            BOARDID="3668"
            SPEC_ARRAY="seeed_t194_bl_spec"
            PAYLOAD_SUFFIX=""
            CAPSULE_NAME="TEGRA_BL.Cap"
            REFERENCE_BUP="${L4T_DIR}/rootfs/opt/ota_package/t19x/bl_only_payload"
            ;;
        recomputer-orin|recomputer-orin-industrial|reserver-orin-industrial|\
        recomputer-orin-j40mini|recomputer-rugged-orin-j401)
            SOC="t23x"
            BOARDID="3767"
            SPEC_ARRAY="seeed_t234_bl_spec"
            PAYLOAD_SUFFIX="_3767"
            CAPSULE_NAME="TEGRA_BL_3767.Cap"
            REFERENCE_BUP="${L4T_DIR}/rootfs/opt/ota_package/t23x/bl_only_payload_3767"
            ;;
        reserver-agx-orin-j501x|reserver-agx-orin-j501x-gmsl)
            SOC="t23x"
            BOARDID="3701"
            SPEC_ARRAY="seeed_t234_bl_spec"
            PAYLOAD_SUFFIX="_3701"
            CAPSULE_NAME="TEGRA_BL_3701.Cap"
            REFERENCE_BUP="${L4T_DIR}/rootfs/opt/ota_package/t23x/bl_only_payload_3701_agx"
            ;;
        *) die "Unsupported board: ${board} (use --list-boards)" ;;
    esac
    printf '%s\n' "${SUPPORTED_BOARDS[@]}" | grep -Fxq "${board}" || \
        die "Board ${board} is absent from ${SPEC_FILE}"
}

check_raw_mb2_unchanged() {
    local raw_mb2="$1"
    git -C "${L4T_DIR}" rev-parse --is-inside-work-tree >/dev/null 2>&1 || return 0
    git -C "${L4T_DIR}" ls-files --error-unmatch "${raw_mb2}" >/dev/null 2>&1 || return 0
    if ! git -C "${L4T_DIR}" diff --quiet -- "${raw_mb2}"; then
        die "${raw_mb2} is modified. The default reference-MB2 policy would discard that change; use --keep-generated-mb2 and validate it on hardware"
    fi
}

build_one() {
    local board="$1"
    board_info "${board}"
    local soc="${SOC}" boardid="${BOARDID}" spec_array="${SPEC_ARRAY}"
    local payload_suffix="${PAYLOAD_SUFFIX}" capsule_name="${CAPSULE_NAME}"
    local reference_bup="${REFERENCE_BUP}"
    local extra_dtbo_source="${EXTRA_DTBO_SOURCE}"
    local additional_dtb_overlay="${ADDITIONAL_DTB_OVERLAY}"
    local payload_name="bl_only_payload${payload_suffix}"
    local out_dir="${OUTPUT_ROOT}/${board}"
    local payload_dir="t23x"
    [[ "${soc}" == "t19x" ]] && payload_dir="t19x"

    [[ -f "${L4T_DIR}/${board}.conf" ]] || die "Missing ${L4T_DIR}/${board}.conf"
    [[ -f "${reference_bup}" ]] || die "Missing NVIDIA reference BUP: ${reference_bup}; run apply_binaries.sh first"
    [[ -f "${L4T_DIR}/rootfs/opt/ota_package/${payload_dir}/BOOTAA64.efi" ]] || \
        die "Missing BOOTAA64.efi; run apply_binaries.sh first"
    for cert in "${SIGNER_PRIVATE_CERT}" "${OTHER_PUBLIC_CERT}" "${TRUSTED_PUBLIC_CERT}"; do
        [[ -f "${cert}" ]] || die "Missing Capsule certificate: ${cert}"
    done
    if [[ -n "${extra_dtbo_source}" ]]; then
        [[ -f "${extra_dtbo_source}" ]] || die "Missing CI DTBO input: ${extra_dtbo_source}"
        cp -f "${extra_dtbo_source}" "${L4T_DIR}/kernel/dtb/"
    fi
    if [[ -n "${additional_dtb_overlay}" ]]; then
        [[ -f "${L4T_DIR}/kernel/dtb/${additional_dtb_overlay}" ]] || \
            die "Missing additional DTB overlay: ${additional_dtb_overlay}"
    fi

    local skus=() spec
    local target_board="${board}"
    local target_boardid="${boardid}"
    # shellcheck disable=SC1090
    source "${SPEC_FILE}"
    local array_ref="${spec_array}[@]"
    for spec in "${!array_ref}"; do
        eval "${spec}"
        [[ "${board}" == "${target_board}" ]] || continue
        # shellcheck disable=SC2154 # boardsku is populated by eval of the spec entry.
        skus+=("${boardsku}")
    done
    board="${target_board}"
    boardid="${target_boardid}"
    [[ "${#skus[@]}" -gt 0 ]] || die "No module SKUs found for ${board}"
    local sku_list
    sku_list="$(IFS=,; echo "${skus[*]}")"

    log "${board}: generating ${#skus[@]} SKU payloads (${sku_list})"
    local generator_args=(-f "${SPEC_FILE}" -e "${spec_array}" -b "${board}")
    [[ "${DEBUG}" -eq 1 ]] && generator_args+=(--debug)
    [[ -n "${PKC_KEY}" ]] && generator_args+=(-u "${PKC_KEY}")
    [[ -n "${SBK_KEY}" ]] && generator_args+=(-v "${SBK_KEY}")
    [[ -n "${USER_KEY}" ]] && generator_args+=(-p "--user_key ${USER_KEY}")
    (
        cd "${L4T_DIR}"
        if [[ -n "${additional_dtb_overlay}" ]]; then
            export ADDITIONAL_DTB_OVERLAY_OPT="${additional_dtb_overlay}"
        fi
        ./l4t_generate_soc_bup.sh "${generator_args[@]}" "${soc}"
    )

    local generated_bup="${L4T_DIR}/bootloader/payloads_${soc}/bl_only_payload"
    [[ -f "${generated_bup}" ]] || die "NVIDIA generator did not create ${generated_bup}"
    mkdir -p "${out_dir}"
    CURRENT_WORK="$(mktemp -d "${TMPDIR:-/tmp}/seeed-bl-ota-${board}.XXXXXX")"
    local final_bup="${CURRENT_WORK}/${payload_name}"
    if [[ "${KEEP_GENERATED_MB2}" -eq 1 ]]; then
        echo "WARNING: keeping locally generated MB2; this payload requires real-board A/B validation" >&2
        cp "${generated_bup}" "${final_bup}"
    else
        if [[ "${soc}" == "t23x" ]]; then
            check_raw_mb2_unchanged "bootloader/mb2_t234.bin"
        fi
        python3 "${BUP_TOOL}" sanitize-mb2 \
            --generated "${generated_bup}" \
            --reference "${reference_bup}" \
            --output "${final_bup}" \
            --report "${CURRENT_WORK}/mb2-report.json" \
            --board "${board}" --boardid "${boardid}" --expect-skus "${sku_list}"
    fi

    # shellcheck disable=SC1091
    source "${L4T_DIR}/nv_tegra/bsp_version"
    local full_version="${BSP_VERSION}-${RELEASE}"
    local fw_version
    fw_version="$(printf '0x%06x' $(((BSP_BRANCH << 16) | (BSP_MAJOR << 8) | BSP_MINOR)))"
    local capsule_guid="bf0d4599-20d4-414e-b2c5-3595b1cda402"
    [[ "${soc}" == "t19x" ]] && capsule_guid="be3f5d68-7654-4ed2-838c-2a2faf901a78"

    log "${board}: signing Capsule with firmware version ${fw_version}"
    python3 "${L4T_DIR}/generate_capsule/Capsule/GenerateCapsule.py" \
        --encode --monotonic-count 1 \
        --fw-version "${fw_version}" --lsv "${fw_version}" \
        --guid "${capsule_guid}" \
        --signer-private-cert "${SIGNER_PRIVATE_CERT}" \
        --other-public-cert "${OTHER_PUBLIC_CERT}" \
        --trusted-public-cert "${TRUSTED_PUBLIC_CERT}" \
        -o "${CURRENT_WORK}/${capsule_name}" "${final_bup}"

    cp "${final_bup}" "${out_dir}/${payload_name}"
    cp "${CURRENT_WORK}/${capsule_name}" "${out_dir}/${capsule_name}"
    [[ ! -f "${CURRENT_WORK}/mb2-report.json" ]] || \
        cp "${CURRENT_WORK}/mb2-report.json" "${out_dir}/mb2-report.json"

    local stock_debs=("${L4T_DIR}"/bootloader/nvidia-l4t-bootloader_"${BSP_VERSION}"-*_arm64.deb)
    [[ "${#stock_debs[@]}" -eq 1 && -f "${stock_debs[0]}" ]] || \
        die "Expected exactly one stock nvidia-l4t-bootloader ${BSP_VERSION} deb"
    local pkg_root="${CURRENT_WORK}/pkgroot"
    mkdir -p "${pkg_root}/DEBIAN" \
        "${pkg_root}/opt/ota_package/${payload_dir}" \
        "${pkg_root}/usr/share/doc/nvidia-l4t-bootloader"
    dpkg-deb -e "${stock_debs[0]}" "${CURRENT_WORK}/stock-control"
    python3 "${BUP_TOOL}" make-postinst \
        --input "${CURRENT_WORK}/stock-control/postinst" \
        --output "${pkg_root}/DEBIAN/postinst" --board "${board}" \
        --boardid "${boardid}" --payload-name "${payload_name}" \
        --capsule-name "${capsule_name}"
    chmod 0755 "${pkg_root}/DEBIAN/postinst"
    cp "${CURRENT_WORK}/stock-control/control" "${pkg_root}/DEBIAN/control"
    cp "${CURRENT_WORK}/${capsule_name}" "${pkg_root}/opt/ota_package/${payload_dir}/"
    cp "${final_bup}" "${pkg_root}/opt/ota_package/${payload_dir}/${payload_name}"
    cp "${L4T_DIR}/rootfs/opt/ota_package/${payload_dir}/BOOTAA64.efi" \
        "${pkg_root}/opt/ota_package/${payload_dir}/"
    cat > "${pkg_root}/usr/share/doc/nvidia-l4t-bootloader/copyright" <<EOF
Seeed carrier configuration and OTA packaging modifications.
Copyright (c) Seeed Studio.
Contains NVIDIA bootloader payloads and scripts distributed with Jetson Linux.
NVIDIA components retain their original licenses and copyright notices.
EOF
    sed -i \
        -e "s|^Version:.*|Version: ${full_version}|" \
        -e "s|^Maintainer:.*|Maintainer: Seeed Studio BSP <jetson@seeed.cc>|" \
        -e "s|^Description:.*|Description: Bootloader OTA payloads for Seeed ${board}|" \
        "${pkg_root}/DEBIAN/control"
    local installed_size
    installed_size="$(du -sk "${pkg_root}" | cut -f1)"
    sed -i "s|^Installed-Size:.*|Installed-Size: ${installed_size}|" "${pkg_root}/DEBIAN/control"
    (
        cd "${pkg_root}"
        find opt usr -type f -print0 | sort -z | xargs -0 md5sum > DEBIAN/md5sums
    )

    local deb="${out_dir}/nvidia-l4t-bootloader-${board}_${full_version}_arm64.deb"
    dpkg-deb --root-owner-group --build "${pkg_root}" "${deb}"
    dpkg-deb -f "${deb}" Package Version Architecture
    dpkg-deb --ctrl-tarfile "${deb}" | tar -xOf - ./postinst | \
        grep -Fq "local expected_board=\"${board}\"" || \
        die "Package carrier guard verification failed"
    (
        cd "${out_dir}"
        sha256sum "$(basename "${deb}")" > "$(basename "${deb}").sha256"
    )
    cat > "${out_dir}/BUILD_INFO.txt" <<EOF
Board: ${board}
SoC: ${soc}
Board ID: ${boardid}
Module SKUs: ${sku_list}
BSP version: ${BSP_VERSION}
Package version: ${full_version}
Firmware/LSV version: ${fw_version}
MB2 policy: $([[ "${KEEP_GENERATED_MB2}" -eq 1 ]] && echo generated || echo NVIDIA-reference)
Reference BUP: ${reference_bup}
Capsule signer private certificate: ${SIGNER_PRIVATE_CERT}
Install: sudo dpkg -i $(basename "${deb}")
Reboot twice to synchronize both bootloader slots; verify with:
  sudo nvbootctrl dump-slots-info
EOF
    log "${board}: package created: ${deb}"
    if [[ "${DEBUG}" -eq 1 ]]; then
        echo "Intermediate files: ${CURRENT_WORK}"
    else
        rm -rf -- "${CURRENT_WORK}"
        CURRENT_WORK=""
    fi
}

for TARGET in "${BUILD_BOARDS[@]}"; do
    build_one "${TARGET}"
done

log "All requested bootloader OTA packages were generated successfully"
