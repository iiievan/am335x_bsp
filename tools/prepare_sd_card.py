"""Prepare a BeagleBone Black FAT32 boot card using Windows Storage cmdlets."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import zlib


BOOT_SIZE = 128 * 1024 * 1024
BOOT_OFFSET = 1024 * 1024
CARD_BUSES = {"SD", "MMC", "USB"}
IDENTITY_FIELDS = ("Number", "Path", "UniqueId", "SerialNumber", "Size", "BusType")
PROTECTED_FLAGS = ("IsBoot", "IsSystem", "BootFromDisk", "IsClustered")
PROJECT_ROOT = Path(__file__).resolve().parent.parent

DISK_LIST = r"""
@{ Disks = @(Get-Disk | Select-Object Number, FriendlyName, SerialNumber, Size,
    @{Name='BusType';Expression={[string]$_.BusType}},
    @{Name='PartitionStyle';Expression={[string]$_.PartitionStyle}}) } |
    ConvertTo-Json -Compress -Depth 4
"""

DISK_INFO = r"""
$d = Get-Disk -Number ([uint32]$env:BBB_SD_DISK_NUMBER)
$parts = @()
if ($d.NumberOfPartitions -gt 0) {
    $parts = @(Get-Partition -DiskNumber $d.Number |
        Select-Object PartitionNumber, IsActive, Offset, Size, AccessPaths,
        @{Name='DriveLetter';Expression={[string]$_.DriveLetter}})
}
@{ Disk = ($d | Select-Object Number, Path, UniqueId, SerialNumber, FriendlyName,
         Size, LogicalSectorSize, IsBoot, IsSystem, BootFromDisk, IsClustered,
         IsOffline, IsReadOnly,
         @{Name='BusType';Expression={[string]$_.BusType}},
         @{Name='PartitionStyle';Expression={[string]$_.PartitionStyle}});
   Partitions = $parts } | ConvertTo-Json -Compress -Depth 5
"""

FORMAT_CARD = r"""
$expected = ConvertFrom-Json -InputObject $env:BBB_SD_EXPECTED_DISK

function Get-CheckedCard {
    $d = Get-Disk -Number ([uint32]$expected.Number)
    if ($d.IsBoot -or $d.IsSystem -or $d.BootFromDisk -or $d.IsClustered -or
        $d.IsOffline -or $d.IsReadOnly -or
        [string]$d.BusType -notin @('SD', 'MMC', 'USB') -or
        $d.LogicalSectorSize -ne 512 -or $d.Size -lt (128MB + 1MB)) {
        throw 'The selected disk is protected or no longer usable as the boot card.'
    }
    foreach ($field in @('Path', 'UniqueId', 'SerialNumber', 'Size', 'BusType')) {
        if ([string]$d.$field -cne [string]$expected.$field) {
            throw 'The selected disk changed. Stop and check the card reader.'
        }
    }
    return $d
}

function Get-RefreshedCard {
    $d = Get-CheckedCard
    Update-Disk -InputObject $d | Out-Null
    return (Get-CheckedCard)
}

$disk = Get-RefreshedCard
if ([string]$disk.PartitionStyle -eq 'GPT' -or $disk.NumberOfPartitions -gt 0) {
    Clear-Disk -InputObject $disk -RemoveData -RemoveOEM -Confirm:$false |
        Out-Null
    $disk = Get-RefreshedCard
}

$initializeError = $null
if ([string]$disk.PartitionStyle -eq 'RAW' -and $disk.NumberOfPartitions -eq 0) {
    try {
        Initialize-Disk -InputObject $disk -PartitionStyle MBR -Confirm:$false |
            Out-Null
    } catch {
        if ($_.FullyQualifiedErrorId -notmatch '^StorageWMI 41001(?:,|$)') {
            throw
        }
        $initializeError = $_
    }
    $disk = Get-RefreshedCard
}
if ([string]$disk.PartitionStyle -ne 'MBR' -or $disk.NumberOfPartitions -ne 0) {
    $state = 'Windows reports {0} with {1} partition(s). Expected empty MBR.' -f
        $disk.PartitionStyle, $disk.NumberOfPartitions
    if ($initializeError) {
        $state += ' Initialize-Disk: ' + $initializeError.Exception.Message
    }
    throw $state
}

$part = New-Partition -InputObject $disk -Size 128MB -Offset 1MB -MbrType FAT32 -IsActive -AssignDriveLetter
[void](Get-CheckedCard)
$volume = Format-Volume -Partition $part -FileSystem FAT32 -NewFileSystemLabel 'BOOT' -AllocationUnitSize 1024 -Force -Confirm:$false
$boot = Get-Partition -DiskNumber ([uint32]$expected.Number) -PartitionNumber 1
$letter = [string]$boot.DriveLetter
if ($volume.FileSystem -ne 'FAT32' -or $volume.FileSystemLabel -ne 'BOOT' -or
    -not $boot.IsActive -or $boot.Size -ne 128MB -or $boot.Offset -ne 1MB -or
    $letter -cnotmatch '^[A-Z]$' -or [string]$volume.DriveLetter -cne $letter) {
    throw 'Windows did not report the expected FAT32 BOOT partition and drive letter.'
}
@{ DriveLetter = $letter } | ConvertTo-Json -Compress
"""


def storage(command, **values):
    """Invoke the installed Windows Storage commands and read their JSON result."""
    windows = Path(os.environ["SystemRoot"])
    binary = Path("WindowsPowerShell/v1.0/powershell.exe")
    powershell = windows / "Sysnative" / binary
    if not powershell.is_file():
        powershell = windows / "System32" / binary

    env = {**os.environ, **{f"BBB_SD_{key}": str(value) for key, value in values.items()}}
    command = (
        "$ErrorActionPreference = 'Stop'; "
        "$WarningPreference = 'SilentlyContinue'; "
        "[Console]::OutputEncoding = [System.Text.Encoding]::UTF8; "
        + command
    )
    result = subprocess.run(
        [str(powershell), "-NoLogo", "-NoProfile", "-NonInteractive", "-Command", command],
        env=env,
        capture_output=True,
    )
    if result.returncode:
        error = result.stderr.decode("utf-8-sig", errors="replace").strip()
        raise RuntimeError(error or f"Windows Storage: exit code {result.returncode}")
    try:
        response = json.loads(result.stdout.decode("utf-8-sig"))
    except (UnicodeError, ValueError) as error:
        raise RuntimeError("Windows Storage did not return a valid response.") from error
    if not isinstance(response, dict):
        raise RuntimeError("Unexpected Windows Storage response.")
    return response


def display_disk(disk):
    serial = str(disk.get("SerialNumber") or "").strip()
    return (f"{disk['Number']:>3}  {disk['FriendlyName']}  "
            f"{disk['BusType']}  {disk['Size'] / 1024**3:.2f} GiB  "
            f"{disk['PartitionStyle']}  {serial}")


def disk_number(value):
    value = value.strip()
    if not re.fullmatch(r"[0-9]{1,10}", value) or int(value) > 2147483647:
        raise argparse.ArgumentTypeError("Enter the physical disk number from the list.")
    return int(value)


def get_disk(number):
    return storage(DISK_INFO, DISK_NUMBER=number)


def validate_disk(disk):
    if any(disk[flag] for flag in PROTECTED_FLAGS):
        raise ValueError("The selected disk is a boot, system or clustered disk.")
    if disk["IsOffline"] or disk["IsReadOnly"] or not str(disk["Path"] or "").strip():
        raise ValueError("The selected disk is offline, write-protected, or has no path.")
    if (disk["BusType"] not in CARD_BUSES or disk["LogicalSectorSize"] != 512 or
            disk["Size"] < BOOT_OFFSET + BOOT_SIZE):
        raise ValueError("Select a suitable SD/MMC/USB disk with 512-byte logical sectors.")
    if disk["PartitionStyle"] not in {"RAW", "MBR", "GPT"}:
        raise ValueError("Unsupported partition style.")


def load_images(build_dir):
    mlo_path = build_dir / "examples/bootloader/MLO"
    app_path = build_dir / "examples/freertos/APP.BIN"
    for path in (mlo_path, app_path):
        if not path.is_file():
            raise ValueError(f"Missing {path}. Build am335x_sd_boot or use --format-only.")

    with mlo_path.open("rb") as file:
        mlo = file.read(8 + 0x1F800 + 1)
    with app_path.open("rb") as file:
        app = file.read(12 + 16 * 1024 * 1024 + 1)

    if not 12 <= len(mlo) <= 8 + 0x1F800:
        raise ValueError(f"Invalid MLO size: {mlo_path}")
    if struct.unpack_from("<II", mlo) != (len(mlo) - 8, 0x402F0400):
        raise ValueError(f"Invalid MLO header: {mlo_path}")

    if not 16 <= len(app) <= 12 + 16 * 1024 * 1024:
        raise ValueError(f"Invalid APP.BIN size: {app_path}")
    magic, size, crc = struct.unpack_from("<4sII", app)
    if magic != b"APP1" or size != len(app) - 12:
        raise ValueError(f"Invalid APP.BIN header: {app_path}")
    if zlib.crc32(memoryview(app)[12:]) != crc:
        raise ValueError(f"APP.BIN failed its CRC-32 check: {app_path}")

    return [(mlo_path, mlo), (app_path, app)]


def protect_sources(partitions, sources):
    paths = [str(path.resolve()).casefold() for path in sources]
    for partition in partitions:
        for mount in partition["AccessPaths"] or ():
            if mount:
                root = mount.rstrip("\\").casefold() + "\\"
                if any(path.startswith(root) for path in paths):
                    raise ValueError(f"Move the script and firmware files off {mount} before erasing.")


def check_destination(expected, letter):
    snapshot = get_disk(expected["Number"])
    disk = snapshot["Disk"]
    validate_disk(disk)
    if any(disk[key] != value for key, value in expected.items()):
        raise RuntimeError("The selected disk changed before copying.")
    if disk["PartitionStyle"] != "MBR":
        raise RuntimeError("The selected disk no longer has the expected MBR layout.")
    for part in snapshot["Partitions"]:
        if (part["PartitionNumber"] == 1 and part["DriveLetter"] == letter and
                part["IsActive"] and part["Offset"] == BOOT_OFFSET and part["Size"] == BOOT_SIZE):
            return
    raise RuntimeError("The assigned drive letter or boot partition changed before copying.")


def prepare(args):
    number = args.disk_number
    if number is None:
        disks = storage(DISK_LIST)["Disks"]
        print("Disk  Name  Bus  Size  Partition style  Serial number")
        for disk in disks:
            if disk["BusType"] in CARD_BUSES:
                print(display_disk(disk))
        if args.dry_run:
            print("Use --disk-number N --dry-run to preview one disk.")
            return
        number = disk_number(input("Enter the physical disk number of the microSD: "))

    snapshot = get_disk(number)
    disk = snapshot["Disk"]
    validate_disk(disk)
    images = [] if args.format_only else load_images(args.build_dir)
    protect_sources(snapshot["Partitions"], [Path(__file__), *(path for path, _ in images)])

    print(display_disk(disk))
    print("Plan: erase all partitions, create MBR and an active 128 MiB FAT32 BOOT partition.")
    for path, _ in images:
        print(f"Copy: {path}")
    if args.dry_run:
        print("Dry run complete. No changes were made.")
        return

    if not ctypes.windll.shell32.IsUserAnAdmin():
        raise RuntimeError("Open Command Prompt or Windows Terminal as Administrator.")
    confirmation = f"ERASE {number}"
    print("ALL PARTITIONS and files on the selected disk will be lost.")
    if input(f"Leave the card connected. Type {confirmation} to continue: ") != confirmation:
        print("Cancelled.")
        return

    print("Formatting. Leave the microSD connected...", flush=True)
    expected = {field: disk[field] for field in IDENTITY_FIELDS}
    letter = storage(FORMAT_CARD, EXPECTED_DISK=json.dumps(expected))["DriveLetter"]
    if not re.fullmatch(r"[A-Z]", letter):
        raise RuntimeError("Windows did not return a valid drive letter.")
    root = Path(f"{letter}:\\")
    for path, data in images:
        check_destination(expected, letter)
        destination = root / path.name
        with destination.open("xb") as file:
            file.write(data)
            file.flush()
            os.fsync(file.fileno())
        if destination.read_bytes() != data:
            raise RuntimeError(f"Read-back verification failed: {destination}")
        print(f"Verified: {destination}")

    print(f"Ready: {root} (MBR / FAT32 / BOOT).")
    if args.format_only:
        print("Copy MLO first, then APP.BIN after building the SD Boot preset.")
    print("Use Safely Remove Hardware in Windows before removing the microSD.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disk-number", type=disk_number, help="physical disk number")
    parser.add_argument("--dry-run", action="store_true", help="preview without changing the disk")
    parser.add_argument("--format-only", action="store_true", help="create BOOT without copying files")
    parser.add_argument(
        "--build-dir", type=Path, default=Path("cmake-build-sd-release"),
        help="CMake build directory, relative to the BSP root unless absolute",
    )
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("Use this tool on Windows.")
    args.build_dir = PROJECT_ROOT / args.build_dir
    try:
        prepare(args)
    except (OSError, ValueError, RuntimeError, argparse.ArgumentTypeError, KeyError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    except (KeyboardInterrupt, EOFError):
        print("\nStopped. Check the card before retrying.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
