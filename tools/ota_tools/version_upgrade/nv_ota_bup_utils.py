#!/usr/bin/env python3
"""Helpers for Seeed bootloader BUP, Capsule, and Debian package generation."""

import argparse
import hashlib
import json
import re
import struct
import sys
from collections import OrderedDict
from dataclasses import dataclass
from pathlib import Path

HEADER = struct.Struct("=16sIIIIII")
ENTRY = struct.Struct("=40sIIII128s")
BUP_MAGIC = b"NVIDIA__BLOB__V3"
CHIP_SKUS = {
    "3767": {"0000": "00:00:00:D3", "0001": "00:00:00:D4",
             "0003": "00:00:00:D5", "0004": "00:00:00:D6",
             "0005": "00:00:00:D5"},
    "3701": {"0000": "00:00:00:D0", "0004": "00:00:00:D2",
             "0005": "00:00:00:D0", "0008": "00:00:00:90"},
}


class BupError(RuntimeError):
    pass


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def decode_c_string(value):
    return value.split(b"\0", 1)[0].decode("ascii")


@dataclass
class Entry:
    index: int
    name: str
    offset: int
    size: int
    version: int
    op_mode: int
    tnspec: str

    def board_info(self):
        if not self.tnspec:
            return None
        fields = self.tnspec.split("-")
        if len(fields) < 7:
            raise BupError("Malformed TNSPEC in entry {}: {!r}".format(
                self.name, self.tnspec))
        return {
            "boardid": fields[0],
            "fab": fields[1],
            "boardsku": fields[2],
            "board": "-".join(fields[6:]).rstrip("-"),
        }


class Bup:
    def __init__(self, path, data):
        self.path = Path(path)
        self.data = bytearray(data)
        if len(self.data) < HEADER.size:
            raise BupError("BUP is too small: {}".format(path))
        values = HEADER.unpack_from(self.data, 0)
        (magic, self.version, self.blob_size, self.header_size,
         self.entry_count, self.blob_type, self.uncomp_size) = values
        if magic != BUP_MAGIC:
            raise BupError("Invalid BUP magic in {}: {!r}".format(path, magic))
        if self.blob_type != 0:
            raise BupError("Only update BUPs are supported: {}".format(path))
        if self.header_size < HEADER.size or self.header_size > len(self.data):
            raise BupError("Invalid BUP header size in {}".format(path))
        if self.blob_size != len(self.data) or self.uncomp_size != len(self.data):
            raise BupError(
                "BUP size mismatch in {}: header={}/{} actual={}".format(
                    path, self.blob_size, self.uncomp_size, len(self.data)))
        table_end = self.header_size + self.entry_count * ENTRY.size
        if table_end > len(self.data):
            raise BupError("Truncated BUP entry table in {}".format(path))
        self.entries = []
        for index in range(self.entry_count):
            item = ENTRY.unpack_from(self.data, self.header_size + index * ENTRY.size)
            entry = Entry(index, decode_c_string(item[0]), item[1], item[2],
                          item[3], item[4], decode_c_string(item[5]))
            if entry.offset < table_end or entry.offset + entry.size > len(self.data):
                raise BupError("Invalid data range for {} in {}".format(
                    entry.name, path))
            self.entries.append(entry)

    @classmethod
    def load(cls, path):
        return cls(path, Path(path).read_bytes())

    def payload(self, entry):
        return bytes(self.data[entry.offset:entry.offset + entry.size])

    def replace_payload(self, entry, payload):
        if len(payload) != entry.size:
            raise BupError(
                "Replacement size mismatch for {}: generated={} reference={}".format(
                    entry.name, entry.size, len(payload)))
        self.data[entry.offset:entry.offset + entry.size] = payload

    def write(self, path):
        Path(path).write_bytes(self.data)


def entry_key(entry):
    info = entry.board_info()
    if info is None:
        return None
    return (entry.name, info["boardid"], info["boardsku"],
            entry.version, entry.op_mode)


def sanitize_mb2(args):
    generated = Bup.load(args.generated)
    reference = Bup.load(args.reference)
    if generated.version != reference.version:
        raise BupError("BUP format versions differ: {} vs {}".format(
            generated.version, reference.version))

    expected_skus = args.expect_skus.split(",")
    expected_set = set(expected_skus)
    generated_mb2 = [entry for entry in generated.entries if entry.name == "mb2"]
    common_mb2 = bool(generated_mb2) and all(not entry.tnspec
                                             for entry in generated_mb2)
    if common_mb2:
        if len(generated_mb2) != 1:
            raise BupError("Expected one common MB2 entry, found {}".format(
                len(generated_mb2)))
        sku_entries = [entry for entry in generated.entries if entry.name == "VER"]
    else:
        if len(generated_mb2) != len(expected_skus):
            raise BupError("Expected {} MB2 entries, found {}".format(
                len(expected_skus), len(generated_mb2)))
        sku_entries = generated_mb2

    for entry in generated.entries:
        info = entry.board_info()
        if info is not None and info["board"] != args.board:
            raise BupError("Unexpected carrier {} in {} (expected {})".format(
                info["board"], entry.tnspec, args.board))

    found_skus = set()
    for entry in sku_entries:
        info = entry.board_info()
        if info is None or info["boardid"] != args.boardid:
            raise BupError("Unexpected SKU source TNSPEC: {}".format(entry.tnspec))
        if info["board"] != args.board:
            raise BupError("SKU source carrier mismatch: {}".format(entry.tnspec))
        found_skus.add(info["boardsku"])
    if found_skus != expected_set:
        raise BupError("SKU mismatch: expected={}, found={}".format(
            sorted(expected_set), sorted(found_skus)))

    replacements = []
    for entry in generated_mb2:
        info = entry.board_info()
        if info is None:
            candidates = [candidate for candidate in reference.entries
                          if candidate.name == entry.name
                          and not candidate.tnspec
                          and candidate.version == entry.version
                          and candidate.op_mode == entry.op_mode]
        else:
            key = entry_key(entry)
            candidates = [candidate for candidate in reference.entries
                          if entry_key(candidate) == key]
        if not candidates:
            raise BupError("No reference MB2 for {}".format(entry.tnspec))
        payloads = {sha256(reference.payload(candidate)): candidate
                    for candidate in candidates}
        if len(payloads) != 1:
            raise BupError("Ambiguous reference MB2 for {}".format(entry.tnspec))
        reference_entry = next(iter(payloads.values()))
        reference_payload = reference.payload(reference_entry)
        old_hash = sha256(generated.payload(entry))
        new_hash = sha256(reference_payload)
        generated.replace_payload(entry, reference_payload)
        replacements.append({
            "tnspec": entry.tnspec,
            "offset": entry.offset,
            "size": entry.size,
            "generated_sha256": old_hash,
            "reference_sha256": new_hash,
            "changed": old_hash != new_hash,
        })
        print("MB2 {}: {} -> {}".format(entry.tnspec, old_hash, new_hash))

    output = Path(args.output)
    generated.write(output)
    report = {
        "board": args.board,
        "boardid": args.boardid,
        "generated_bup": str(args.generated),
        "reference_bup": str(args.reference),
        "output_bup": str(output),
        "output_sha256": sha256(output.read_bytes()),
        "mb2_replacements": replacements,
    }
    if args.report:
        Path(args.report).write_text(json.dumps(report, indent=2) + "\n")
    print("Verified MB2 entries for {} SKU(s); output SHA-256: {}".format(
        len(replacements), report["output_sha256"]))


def parse_spec_file(path):
    entries = []
    text = Path(path).read_text()
    for array_name in ("seeed_t194_bl_spec", "seeed_t234_bl_spec"):
        array_match = re.search(
            r"^" + re.escape(array_name) + r"=\(\s*\n(.*?)^\)",
            text, re.M | re.S)
        if array_match is None:
            raise BupError("Missing {} in {}".format(array_name, path))
        for match in re.finditer(r"^\s*'([^']+)'\s*$", array_match.group(1), re.M):
            fields = {}
            for item in match.group(1).split(";"):
                if "=" in item:
                    key, value = item.split("=", 1)
                    fields[key] = value
            if fields.get("bup_type") == "bl" and "boardid" in fields:
                entries.append(fields)
    if not entries:
        raise BupError("No Seeed bootloader specifications found in {}".format(path))
    return entries


def soc_for_boardid(boardid):
    return "t19x" if boardid in {"2888", "3668"} else "t23x"


def list_boards(args):
    grouped = OrderedDict()
    for entry in parse_spec_file(args.spec):
        board = entry["board"]
        if board not in grouped:
            grouped[board] = {"boardid": entry["boardid"], "skus": []}
        grouped[board]["skus"].append(entry["boardsku"])
    for board, info in grouped.items():
        if args.names_only:
            print(board)
        else:
            print("{:36s} {} boardid={} skus={}".format(
                board, soc_for_boardid(info["boardid"]), info["boardid"],
                ",".join(info["skus"])))


def ci_entries(path):
    found = {}
    chip_warnings = set()
    for line_number, line in enumerate(Path(path).read_text().splitlines(), 1):
        if "l4t_initrd_flash.sh" not in line or "--no-flash" not in line:
            continue
        tokens = line.split()
        board = next((token for token in tokens
                      if token.startswith(("recomputer-", "reserver-"))), None)
        values = {}
        for key in ("BOARDID", "BOARDSKU", "CHIP_SKU"):
            match = re.search(r"\b" + key + r"=([^\s]+)", line)
            values[key] = match.group(1) if match else ""
        if board is None or not values["BOARDID"] or not values["BOARDSKU"]:
            continue
        key = (values["BOARDID"], values["BOARDSKU"], board)
        found[key] = line_number
        expected_chip = CHIP_SKUS.get(values["BOARDID"], {}).get(values["BOARDSKU"])
        if expected_chip and values["CHIP_SKU"] and values["CHIP_SKU"] != expected_chip:
            chip_warnings.add("{}:{} {} SKU {} has CHIP_SKU={}, expected {}".format(
                path, line_number, board, values["BOARDSKU"], values["CHIP_SKU"],
                expected_chip))
    return found, sorted(chip_warnings)


def check_ci(args):
    specs = {(entry["boardid"], entry["boardsku"], entry["board"])
             for entry in parse_spec_file(args.spec)}
    ci, warnings = ci_entries(args.ci)
    ci_set = set(ci)
    missing = sorted(ci_set - specs)
    extra = sorted(specs - ci_set)
    for warning in warnings:
        print("WARNING: " + warning)
    print("CI combinations: {}; specification combinations: {}".format(
        len(ci_set), len(specs)))
    for boardid, sku, board in missing:
        print("MISSING from spec: board={} boardid={} sku={}".format(
            board, boardid, sku))
    for boardid, sku, board in extra:
        print("NOT IN CI: board={} boardid={} sku={}".format(
            board, boardid, sku))
    if missing or extra:
        raise BupError("CI and Seeed board specifications are out of sync")
    print("All CI board/SKU combinations are covered by the OTA specifications")


def make_postinst(args):
    text = Path(args.input).read_text()
    function = '''compare_specs_to_select_payloads () {
    local compatible_spec=""
    local board_id=""
    local expected_board="__BOARD__"
    local expected_boardid="__BOARDID__"

    compatible_spec=$( awk '/COMPATIBLE_SPEC/ {print $2}' "${BOOT_CTRL_CONF}" )
    if [ "${compatible_spec}" = "" ]; then
        echo "ERROR. Invalid COMPATIBLE_SPEC."
        return 1
    fi
    if [[ "${compatible_spec}" != *"-${expected_board}-" ]]; then
        echo "ERROR. This package is for ${expected_board}, not ${compatible_spec}."
        return 1
    fi

    board_id=$( echo "${compatible_spec}" | awk -F"-" '{print $1}' )
    if [[ "${board_id}" != "${expected_boardid}" ]]; then
        echo "ERROR. This package is for board ID ${expected_boardid}, not ${board_id}."
        return 1
    fi
    case "${chipid}" in
        0x19|0x23)
            bl_only_payload="__PAYLOAD_NAME__"
            capsule_payload="__CAPSULE_NAME__"
            ;;
        *)
            echo "ERROR. Unrecognized chip ID: ${chipid}."
            return 1
            ;;
    esac
    return 0
}'''
    function = function.replace("__BOARD__", args.board)
    function = function.replace("__BOARDID__", args.boardid)
    function = function.replace("__PAYLOAD_NAME__", args.payload_name)
    function = function.replace("__CAPSULE_NAME__", args.capsule_name)
    pattern = r"compare_specs_to_select_payloads \(\) \{.*?\n\}"
    updated, count = re.subn(pattern, function, text, count=1, flags=re.S)
    if count != 1:
        raise BupError("Could not replace payload selection in {}".format(args.input))
    Path(args.output).write_text(updated)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subparsers = parser.add_subparsers(dest="command", required=True)

    sanitize = subparsers.add_parser("sanitize-mb2")
    sanitize.add_argument("--generated", required=True)
    sanitize.add_argument("--reference", required=True)
    sanitize.add_argument("--output", required=True)
    sanitize.add_argument("--report")
    sanitize.add_argument("--board", required=True)
    sanitize.add_argument("--boardid", required=True)
    sanitize.add_argument("--expect-skus", required=True,
                          help="Comma-separated module SKU list")
    sanitize.set_defaults(func=sanitize_mb2)

    listing = subparsers.add_parser("list-boards")
    listing.add_argument("--spec", required=True)
    listing.add_argument("--names-only", action="store_true")
    listing.set_defaults(func=list_boards)

    check = subparsers.add_parser("check-ci")
    check.add_argument("--spec", required=True)
    check.add_argument("--ci", required=True)
    check.set_defaults(func=check_ci)

    postinst = subparsers.add_parser("make-postinst")
    postinst.add_argument("--input", required=True)
    postinst.add_argument("--output", required=True)
    postinst.add_argument("--board", required=True)
    postinst.add_argument("--boardid", required=True)
    postinst.add_argument("--payload-name", required=True)
    postinst.add_argument("--capsule-name", required=True)
    postinst.set_defaults(func=make_postinst)

    args = parser.parse_args()
    try:
        args.func(args)
    except (BupError, OSError) as error:
        print("ERROR: {}".format(error), file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
