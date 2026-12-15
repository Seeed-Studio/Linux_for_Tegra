#!/usr/bin/env python3
"""Fail if a workspace or rootfs contains mounts in the caller's namespace."""

import argparse
import os
from pathlib import Path
import re
import sys


MOUNT_ESCAPE = re.compile(r"\\([0-7]{3})")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    directory = parser.parse_args().directory
    if not directory.is_absolute():
        parser.error("directory must be an absolute path")

    try:
        directory = directory.resolve()
        if directory == Path("/"):
            parser.error("refusing to use / as a workspace directory")

        # Read mountinfo directly to catch same-filesystem and stacked bind mounts.
        # The target is the checkout-side path, such as rootfs/dev/pts or rootfs/sys.
        mountinfo = Path("/proc/self/mountinfo").read_text(errors="surrogateescape")
        if not mountinfo:
            raise ValueError("/proc/self/mountinfo is empty")

        job_id = os.environ.get("CI_JOB_ID")
        job = f" in CI job {job_id}" if job_id else ""
        found = False
        for entry in mountinfo.rstrip("\n").split("\n"):
            mount_fields, filesystem_fields = entry.split(" - ", 1)
            target = Path(MOUNT_ESCAPE.sub(
                lambda match: chr(int(match[1], 8)), mount_fields.split(" ")[4]
            ))
            if target == directory or directory in target.parents:
                filesystem = filesystem_fields.split(" ")[0]
                print(f"Mount under {str(directory)!r}{job}: {str(target)!r} ({filesystem})",
                      file=sys.stderr)
                found = True
    except (OSError, RuntimeError, ValueError, IndexError) as error:
        print(f"Could not check mounts under {str(directory)!r}: {error}", file=sys.stderr)
        return 1

    return int(found)


if __name__ == "__main__":
    sys.exit(main())
