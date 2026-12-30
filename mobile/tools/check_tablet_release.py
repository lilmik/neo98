#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Inspect tablet release archives locally, without extraction or external tools."""

from __future__ import annotations

import argparse
import plistlib
import stat
import struct
import sys
import unicodedata
import zipfile
from pathlib import Path

IPA_ROOT = "Payload/Neo98.app/"
REQUIRED_LIBS = {"libapp.so", "libflutter.so", "libneo98.so"}
MAX_METADATA = 4 * 1024 * 1024
MAX_ENTRY = 256 * 1024 * 1024
MAX_TOTAL = 1024 * 1024 * 1024
MAX_ENTRIES = 10000
FORBIDDEN_SUFFIXES = {
    ".iso", ".cue", ".binpack", ".qcow", ".qcow2", ".img", ".vhd",
    ".vhdx", ".vmdk", ".dmg", ".ima", ".flp", ".zip", ".7z", ".rar",
    ".exe", ".com", ".pif", ".lnk", ".reg", ".registry", ".cab", ".msi",
    ".p12", ".pfx", ".key", ".jks", ".keystore", ".mobileprovision",
    ".provisionprofile", ".entitlements", ".udid", ".pem", ".dsym",
    ".tar", ".gz", ".xz", ".bz2", ".sqlite", ".sqlite3", ".db",
    ".xcarchive", ".log", ".crash", ".ips", ".trace", ".sav",
}
FORBIDDEN_PARTS = {
    "_codesignature", "coderesources", "__macosx", ".ds_store", "private",
    "windows", "win98", "system.dat", "user.dat", "system.ini", "win.ini",
    "credentials", "secrets", "id_rsa", "id_ed25519", ".env", "games",
    "kernel_blob.bin", "isolate_snapshot_data", "vm_snapshot_data",
    "neo98.debug.dylib", ".git", ".neo98-setup.json", ".neo98-index",
    ".neo98-package-d", "deviceinfo.plist", "provisioneddevices", "documents",
}
METADATA_SUFFIXES = {".plist", ".json", ".xml", ".xcprivacy", ".properties", ".textproto"}
TRIAL_MARKERS = (
    b"Neo98Trial", b"Neo98GfxTrial", b"N98GFX.EXE", b"N98palette",
    b"trial_dp2_read", b"Neo98Probe", b"Neo98Proc", b"Neo98Video",
    b"Neo98-Tablet-Trial", b'"boot_trace"', b"NEO98_TEST_FEX_DENY",
    b"NEO98_TEST_RUN", b"NEO98_TEST_PACKAGE", b"--test-browser-bench",
    b"--test-browser-home", b"--test-energy",
    b"-----BEGIN PRIVATE KEY-----", b"-----BEGIN RSA PRIVATE KEY-----",
    b"-----BEGIN EC PRIVATE KEY-----", b"-----BEGIN OPENSSH PRIVATE KEY-----",
    b"-----BEGIN ENCRYPTED PRIVATE KEY-----",
)
MARKERS = tuple(marker.lower() for marker in TRIAL_MARKERS)


class CheckError(Exception):
    pass


def require(condition: bool, message: str) -> None:
    if not condition:
        raise CheckError(message)


def entries(archive: zipfile.ZipFile) -> dict[str, zipfile.ZipInfo]:
    """Reject unsafe, ambiguous, or excessive archive entries."""
    result = {}
    normalized = set()
    total = 0
    require(len(archive.infolist()) <= MAX_ENTRIES, "Too many ZIP entries")
    require(not archive.comment, "Unexpected ZIP archive comment")
    for info in archive.infolist():
        name = info.filename
        parts = name.removesuffix("/").split("/")
        require(info.orig_filename == name and not any(ord(c) < 32 for c in name)
                and "\\" not in name and ":" not in name
                and all(part not in ("", ".", "..") for part in parts),
                "Unsafe ZIP entry path")
        key = unicodedata.normalize("NFC", name.removesuffix("/")).casefold()
        require(key not in normalized, "Duplicate or ambiguous ZIP entry path")
        normalized.add(key)
        mode = stat.S_IFMT(info.external_attr >> 16)
        require(mode in (0, stat.S_IFDIR if info.is_dir() else stat.S_IFREG),
                "ZIP entry has unsafe file type")
        require(not info.flag_bits & 1, "Encrypted ZIP entry")
        require(not info.comment, "Unexpected ZIP entry comment")
        require(info.file_size <= MAX_ENTRY, "Oversized ZIP entry")
        if Path(name.lower()).suffix in METADATA_SUFFIXES:
            require(info.file_size <= MAX_METADATA, "Oversized metadata entry")
        require(not info.is_dir() or info.file_size == 0, "Nonempty ZIP directory")
        total += info.file_size
        require(total <= MAX_TOTAL, "Excessive uncompressed archive size")
        for part in parts:
            low = part.casefold()
            require(low not in FORBIDDEN_PARTS and not low.startswith("._")
                    and Path(low).suffix not in FORBIDDEN_SUFFIXES,
                    "Archive contains a forbidden payload path")
        require(not any(marker in name.encode().lower() for marker in MARKERS),
                "Archive contains a forbidden marker in an entry path")
        result[name] = info
    files = {unicodedata.normalize("NFC", name).casefold() for name, info in result.items()
             if not info.is_dir()}
    for name in result:
        parents = unicodedata.normalize("NFC", name.removesuffix("/")).casefold().split("/")[:-1]
        for index in range(1, len(parents) + 1):
            require("/".join(parents[:index]) not in files,
                    "ZIP file is also used as a directory")
    return result


def scan(archive: zipfile.ZipFile, info: zipfile.ZipInfo,
         markers: tuple[bytes, ...] = MARKERS) -> None:
    """Scan all uncompressed bytes in bounded blocks and validate ZIP CRC."""
    tail = b""
    overlap = max(map(len, markers)) - 1
    with archive.open(info) as source:
        while chunk := source.read(1024 * 1024):
            sample = (tail + chunk).lower()
            for marker in markers:
                require(marker not in sample, f"Archive contains forbidden marker {marker.decode()}")
            tail = sample[-overlap:]


def metadata(archive: zipfile.ZipFile, info: zipfile.ZipInfo) -> bytes:
    require(not info.is_dir() and info.file_size <= MAX_METADATA, "Invalid metadata size")
    return archive.read(info)


def check_ipa(path: Path) -> int:
    with zipfile.ZipFile(path) as archive:
        members = entries(archive)
        require(all(name == "Payload/" or name.startswith(IPA_ROOT) for name in members),
                "IPA must contain only Payload/Neo98.app")
        required = ("Info.plist", "Neo98", "Frameworks/App.framework/App",
                    "Frameworks/Flutter.framework/Flutter")
        require(all(IPA_ROOT + name in members and members[IPA_ROOT + name].file_size > 0
                    for name in required), "Missing required IPA application files")
        plist = plistlib.loads(metadata(archive, members[IPA_ROOT + "Info.plist"]))
        require(isinstance(plist, dict), "Invalid app Info.plist")
        require(plist.get("CFBundleExecutable") == "Neo98", "Unexpected IPA executable")
        require(plist.get("CFBundleSupportedPlatforms") == ["iPhoneOS"]
                and plist.get("DTPlatformName") == "iphoneos", "IPA must target physical iOS")
        family = plist.get("UIDeviceFamily")
        require(isinstance(family, list) and 2 in family, "IPA must support iPad")
        require(plist.get("UIFileSharingEnabled") is True
                and plist.get("LSSupportsOpeningDocumentsInPlace") is True,
                "IPA must enable file sharing and opening documents in place")
        require(not plist.get("get-task-allow") and not plist.get("NSBonjourServices"),
                "IPA has debug entitlement or Bonjour service configuration")
        for info in members.values():
            markers = MARKERS
            if info.filename == IPA_ROOT + "Neo98":
                markers += (b"--test-mark",)
            if info.filename == IPA_ROOT + "Frameworks/Flutter.framework/Flutter":
                markers += (b"vm service listening", b"_dartvmservice._tcp", b"debug mode")
            scan(archive, info, markers)
        return len(members)


def check_apk(path: Path) -> int:
    with zipfile.ZipFile(path) as archive:
        members = entries(archive)
        for name in ("AndroidManifest.xml", "classes.dex"):
            require(name in members and members[name].file_size > 0, "Missing APK application files")
        manifest = metadata(archive, members["AndroidManifest.xml"])
        for encoding in ("utf-8", "utf-16-le"):
            require("org.neo98.mobile.trial".encode(encoding) not in manifest,
                    "APK contains a trial application ID")
        libraries = set()
        for name, info in members.items():
            if name.endswith(".so") or (name.startswith("lib/") and not info.is_dir()):
                parts = name.split("/")
                require(len(parts) == 3 and parts[:2] == ["lib", "arm64-v8a"]
                        and parts[2].endswith(".so"), "APK must contain only ARM64 native libraries")
                with archive.open(info) as source:
                    header = source.read(64)
                require(len(header) == 64 and header[:7] == b"\x7fELF\x02\x01\x01"
                        and struct.unpack_from("<H", header, 18)[0] == 183,
                        "APK native library is not AArch64 ELF64")
                libraries.add(parts[2])
            markers = MARKERS
            if name == "lib/arm64-v8a/libflutter.so":
                markers += (b"vm service listening", b"debug mode")
            scan(archive, info, markers)
        require(REQUIRED_LIBS <= libraries, "Missing required ARM64 libraries")
        return len(members)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ipa", type=Path)
    parser.add_argument("apk", type=Path)
    args = parser.parse_args()
    try:
        ipa_count = check_ipa(args.ipa)
        apk_count = check_apk(args.apk)
    except (CheckError, OSError, ValueError, RuntimeError, zipfile.BadZipFile,
            plistlib.InvalidFileException, NotImplementedError) as exc:
        print(f"Tablet release check failed: {exc}", file=sys.stderr)
        return 1
    print(f"Tablet release check passed: IPA {ipa_count} entries, APK {apk_count} entries")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
