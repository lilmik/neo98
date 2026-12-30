#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Read-only checks for a locally built Neo98 Android APK."""

from __future__ import annotations

import argparse
import struct
import sys
import zipfile
from pathlib import Path

PAGE_SIZE = 16 * 1024
REQUIRED_LIBS = {"libneo98.so", "libapp.so", "libflutter.so"}
FORBIDDEN_MARKERS = (
    b"Neo98Trial",
    b"Neo98GfxTrial",
    b"N98GFX.EXE",
    b"N98palette",
    b"trial_dp2_read",
    b"Neo98Probe",
    b"Neo98Proc",
    b"Neo98Video",
    b"Neo98-Tablet-Trial",
    b'"boot_trace"',
    b"NEO98_TEST_FEX_DENY",
)
DISK_IMAGE_SUFFIXES = (".iso", ".qcow", ".qcow2", ".img", ".vhd", ".vhdx", ".vmdk",
                       ".zip", ".7z", ".rar", ".exe", ".pif", ".lnk", ".registry")
# These two runtime environment names occur only in host_fex_cpu.cpp.
# The CMake version label is dropped by the linker in stripped Android builds.
FEX_MARKERS = (b"NEO98_FEX_STATS", b"NEO98_FEX_CRC_MIXED")


class CheckError(Exception):
    pass


def fail(message: str) -> None:
    raise CheckError(message)


def elf_load_segments(data: bytes, name: str) -> int:
    """Validate ELF identity and PT_LOAD alignment, returning segment count."""
    if len(data) < 64 or data[:4] != b"\x7fELF":
        fail(f"{name}: not an ELF64 file")
    if data[4] != 2 or data[5] != 1 or data[6] != 1:
        fail(f"{name}: expected ELF64 little-endian version 1")
    # e_machine is at byte 18 in both ELF32 and ELF64 headers.
    if struct.unpack_from("<H", data, 18)[0] != 183:
        fail(f"{name}: expected AArch64 ELF (e_machine=183)")
    e_phoff = struct.unpack_from("<Q", data, 32)[0]
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 54)
    if e_phentsize < 56:
        fail(f"{name}: invalid ELF64 program-header size {e_phentsize}")
    if e_phoff > len(data) or e_phnum > (len(data) - e_phoff) // e_phentsize:
        fail(f"{name}: truncated ELF program-header table")
    loads = 0
    for index in range(e_phnum):
        offset = e_phoff + index * e_phentsize
        p_type, = struct.unpack_from("<I", data, offset)
        if p_type != 1:  # PT_LOAD
            continue
        loads += 1
        p_offset, p_vaddr = struct.unpack_from("<QQ", data, offset + 8)
        p_align, = struct.unpack_from("<Q", data, offset + 48)
        if p_align < PAGE_SIZE or p_align & (p_align - 1):
            fail(f"{name}: PT_LOAD[{index}] p_align={p_align} is below 16KB or not a power of two")
        if p_offset % PAGE_SIZE != p_vaddr % PAGE_SIZE:
            fail(f"{name}: PT_LOAD[{index}] p_offset and p_vaddr are not 16KB congruent")
    if not loads:
        fail(f"{name}: contains no PT_LOAD segments")
    return loads


def scan_entry(archive: zipfile.ZipFile, info: zipfile.ZipInfo, markers: tuple[bytes, ...]) -> bytes:
    """Read an entry in bounded chunks and report any marker found."""
    tail = b""
    longest = max(map(len, markers), default=1)
    with archive.open(info) as source:
        while True:
            chunk = source.read(1024 * 1024)
            if not chunk:
                break
            sample = (tail + chunk).lower()
            for marker in markers:
                if marker.lower() in sample:
                    fail(f"{info.filename}: contains forbidden marker {marker.decode('ascii')}")
            tail = sample[-(longest - 1):] if longest > 1 else b""
    return b""


def local_data_offset(archive: zipfile.ZipFile, info: zipfile.ZipInfo) -> int:
    """Return the first byte of a ZIP member's data from its local header."""
    fp = archive.fp
    if fp is None:
        fail("APK archive is closed")
    fp.seek(info.header_offset)
    header = fp.read(30)
    if len(header) != 30 or header[:4] != b"PK\x03\x04":
        fail(f"{info.filename}: invalid ZIP local header")
    name_len, extra_len = struct.unpack_from("<HH", header, 26)
    return info.header_offset + 30 + name_len + extra_len


def check_apk(path: Path, engine: str | None, vulkan=False) -> tuple[int, int, int]:
    try:
        archive = zipfile.ZipFile(path, "r")
    except (OSError, zipfile.BadZipFile) as exc:
        fail(f"cannot open APK: {exc}")

    with archive:
        entries = archive.infolist()
        names = [entry.filename for entry in entries]
        bad_images = [name for name in names if name.lower().endswith(DISK_IMAGE_SUFFIXES)]
        if bad_images:
            fail("APK contains disk-image payload: " + ", ".join(bad_images[:5]))

        native_dirs = set()
        for entry in entries:
            parts = entry.filename.split("/")
            if parts[0] == "lib" and len(parts) >= 3:
                native_dirs.add(parts[1])
        native = [entry for entry in entries if entry.filename.lower().endswith(".so")]
        if not native:
            fail("APK contains no native .so files")
        for entry in native:
            parts = entry.filename.split("/")
            if len(parts) < 3 or parts[0] != "lib":
                fail(f"native library is outside the standard lib/<abi>/ layout: {entry.filename}")
        if native_dirs != {"arm64-v8a"}:
            fail("expected native ABI set {arm64-v8a}, found " + ", ".join(sorted(native_dirs)))

        library_names = {entry.filename.rsplit("/", 1)[-1] for entry in native}
        missing = sorted(REQUIRED_LIBS - library_names)
        if missing:
            fail("missing required native libraries: " + ", ".join(missing))

        for entry in entries:
            low_name = entry.filename.lower()
            if any(marker.lower().decode("ascii") in low_name for marker in FORBIDDEN_MARKERS):
                fail(f"{entry.filename}: forbidden QA/private marker in entry name")
            scan_entry(archive, entry, FORBIDDEN_MARKERS)

        elf_count = 0
        direct_count = 0
        fex_found = False
        for entry in native:
            data = archive.read(entry)
            elf_load_segments(data, entry.filename)
            elf_count += 1
            if entry.filename.rsplit("/", 1)[-1] == "libneo98.so":
                if vulkan:
                    for symbol in (b"vkCreateAndroidSurfaceKHR", b"vkQueuePresentKHR", b"vkCmdDrawIndexed"):
                        if symbol not in data:
                            fail(f"Missing Android Vulkan entry point: {symbol.decode()}")
                count = sum(marker in data for marker in FEX_MARKERS)
                if 0 < count < len(FEX_MARKERS):
                    fail("libneo98.so: inconsistent FEX provider markers")
                fex_found = count == len(FEX_MARKERS)
            if entry.compress_type == zipfile.ZIP_STORED:
                offset = local_data_offset(archive, entry)
                if offset % PAGE_SIZE:
                    fail(f"{entry.filename}: stored APK data offset {offset} is not 16KB aligned")
                direct_count += 1

        if engine == "fex" and not fex_found:
            fail("--engine=fex requested, but libneo98.so lacks the FEX provider markers")
        if engine == "reuse" and fex_found:
            fail("--engine=reuse requested, but libneo98.so contains FEX")
    return len(native), elf_count, direct_count


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("apk", type=Path, help="APK file to inspect")
    parser.add_argument("--engine", choices=("fex", "reuse"), help="check the explicit FEX build marker")
    parser.add_argument("--vulkan", action="store_true", help="require Android Vulkan renderer and presentation")
    args = parser.parse_args(argv)
    try:
        native_count, elf_count, direct_count = check_apk(args.apk, args.engine, args.vulkan)
    except (CheckError, OSError, zipfile.BadZipFile) as exc:
        print(f"APK check failed: {exc}", file=sys.stderr)
        return 1
    engine_summary = f", engine={args.engine}" if args.engine else ""
    print(f"APK check passed: {native_count} native libraries, {elf_count} AArch64 ELF64 files, "
          f"{direct_count} stored .so files 16KB-aligned{engine_summary}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
