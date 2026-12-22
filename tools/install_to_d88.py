#!/usr/bin/env python3
"""Install LOVENEST.EXE and its resources into a FAT disk image.

The existing files in the image (for example TEST.TXT in imgs/hello.d88)
are read with 98Bridge, copied into a temporary staging directory, the new
executable, background resource and PCM sound resource are added there, and
the FAT image is rebuilt by 98Bridge's
FATFilesystem.write_back_from_directory().
"""

from __future__ import annotations

import argparse
import logging
import shutil
import sys
import tempfile
from pathlib import Path

WORKSPACE = Path(__file__).resolve().parent.parent.parent
PROJECT = WORKSPACE / "LoveNest98"
BRIDGE_DIR = WORKSPACE / "98Bridge"
RESOURCE_NAME = "LOVENEST.RES"
SOUND_NAME = "LOVENEST.SND"


def iter_root_files(fat_fs, path: str = "/"):
    """Yield (name, bytes) for all files below *path*, recursively."""
    for entry in fat_fs.list_dir(path) or []:
        ext = entry.ext.strip()
        filename = entry.name.strip() + (("." + ext) if ext else "")
        child_path = path.rstrip("/") + "/" + filename
        if entry.is_directory:
            yield from iter_root_files(fat_fs, child_path)
        else:
            yield child_path.lstrip("/"), fat_fs.read_file(entry)


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "image", nargs="?",
        default=str(WORKSPACE / "imgs" / "hello.d88"),
        help="target disk image (default: imgs/hello.d88 in the workspace)",
    )
    parser.add_argument(
        "exe", nargs="?",
        default=str(PROJECT / "LOVENEST.EXE"),
        help="executable to install (default: LoveNest98/LOVENEST.EXE)",
    )
    parser.add_argument(
        "resource", nargs="?",
        default=str(PROJECT / RESOURCE_NAME),
        help="background resource file to install (default: LoveNest98/LOVENEST.RES)",
    )
    parser.add_argument(
        "sound", nargs="?",
        default=str(PROJECT / SOUND_NAME),
        help="PCM sound resource file to install (default: LoveNest98/LOVENEST.SND)",
    )
    args = parser.parse_args(argv)

    image_path = Path(args.image).resolve()
    exe_path = Path(args.exe).resolve()
    resource_path = Path(args.resource).resolve()
    sound_path = Path(args.sound).resolve()
    if not image_path.is_file():
        raise FileNotFoundError(f"disk image not found: {image_path}")
    if not exe_path.is_file():
        raise FileNotFoundError(f"executable not found: {exe_path}")
    if not resource_path.is_file():
        raise FileNotFoundError(f"resource file not found: {resource_path}")
    if not sound_path.is_file():
        raise FileNotFoundError(f"sound resource not found: {sound_path}")

    stem, dot, suffix = exe_path.name.partition(".")
    if not dot or len(stem) > 8 or len(suffix) > 3:
        raise ValueError(f"executable name is not DOS 8.3: {exe_path.name}")
    rstem, rdot, rsuffix = resource_path.name.partition(".")
    if not rdot or len(rstem) > 8 or len(rsuffix) > 3:
        raise ValueError(f"resource name is not DOS 8.3: {resource_path.name}")
    sstem, sdot, ssuffix = sound_path.name.partition(".")
    if not sdot or len(sstem) > 8 or len(ssuffix) > 3:
        raise ValueError(f"sound name is not DOS 8.3: {sound_path.name}")

    logging.getLogger("pc98mount").setLevel(logging.WARNING)
    sys.path.insert(0, str(BRIDGE_DIR))
    import pc98mount  # noqa: F401  (registers 98Bridge's core formats/FAT)
    from disk_image import open_image
    from fat_fs import FATFilesystem

    disk = open_image(str(image_path))
    fat_fs = FATFilesystem(disk)
    if not fat_fs.bpb_is_valid:
        raise RuntimeError(f"{image_path}: no valid FAT BPB ({fat_fs.write_back_status})")

    with tempfile.TemporaryDirectory(prefix="lovenest98-install-") as temp:
        staging = Path(temp)
        existing = list(iter_root_files(fat_fs))
        for relative_name, data in existing:
            destination = staging / relative_name
            destination.parent.mkdir(parents=True, exist_ok=True)
            destination.write_bytes(data)

        shutil.copyfile(exe_path, staging / exe_path.name)
        shutil.copyfile(resource_path, staging / resource_path.name)
        shutil.copyfile(sound_path, staging / sound_path.name)

        files_written, dirs_written = fat_fs.write_back_from_directory(str(staging))

    # Re-open the image from disk and verify the contents 98Bridge wrote.
    verify_disk = open_image(str(image_path))
    verify_fat = FATFilesystem(verify_disk)
    verify_files = dict(iter_root_files(verify_fat))
    targets = {
        exe_path.name.upper(): exe_path.read_bytes(),
        resource_path.name.upper(): resource_path.read_bytes(),
        sound_path.name.upper(): sound_path.read_bytes(),
    }
    for target, data in targets.items():
        if verify_files.get(target) != data:
            raise RuntimeError(f"verification failed: {target} was not written intact")
    for relative_name, data in existing:
        if relative_name.upper() in targets:
            continue  # intentionally replaced by the new build
        if verify_files.get(relative_name.upper()) != data:
            raise RuntimeError(f"verification failed: existing file {relative_name} changed")

    print(f"installed {exe_path.name} ({exe_path.stat().st_size} bytes) into {image_path}")
    print(f"installed {resource_path.name} ({resource_path.stat().st_size} bytes) into {image_path}")
    print(f"installed {sound_path.name} ({sound_path.stat().st_size} bytes) into {image_path}")
    print(f"98Bridge write-back: {files_written} files, {dirs_written} directories")
    for name in sorted(verify_files):
        print(f"  {name:12s} {len(verify_files[name]):8d} bytes")
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main(sys.argv[1:]))
    except Exception as exc:  # noqa: BLE001 - command-line tool error report
        print(f"error: {exc}", file=sys.stderr)
        raise SystemExit(1)
