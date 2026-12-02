"""Format a BeagleBone Black microSD as MBR with FAT32 BOOT and exFAT DATA."""

import argparse
import ctypes
import json
import os
from pathlib import Path
import re
import shutil
import stat
import subprocess
import sys
import time


SECTOR_SIZE = 512
BOOT_SIZE = 128 * 1024 * 1024
BOOT_OFFSET = 1024 * 1024
DATA_OFFSET = BOOT_OFFSET + BOOT_SIZE
MBR_MAX_SIZE = 2 * 1024**4
CARD_BUSES = {"SD", "MMC", "USB"}
IDENTITY_FIELDS = ("Number", "Path", "UniqueId", "SerialNumber", "Size", "BusType")
PROTECTED_FLAGS = ("IsBoot", "IsSystem", "BootFromDisk", "IsClustered")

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
        Select-Object AccessPaths)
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
$bootSize = [uint64]$env:BBB_SD_BOOT_SIZE
$bootOffset = [uint64]$env:BBB_SD_BOOT_OFFSET
$dataOffset = $bootOffset + $bootSize

function Get-CheckedCard {
    $d = Get-Disk -Number ([uint32]$expected.Number)
    if ($d.IsBoot -or $d.IsSystem -or $d.BootFromDisk -or $d.IsClustered -or
        $d.IsOffline -or $d.IsReadOnly -or
        [string]$d.BusType -notin @('SD', 'MMC', 'USB') -or
        $d.LogicalSectorSize -ne 512 -or $d.Size -le $dataOffset -or $d.Size -gt 2TB) {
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

function Clear-EmptyGptLayout {
    $commands = [System.IO.Path]::GetTempFileName()
    try {
        $disk = Get-CheckedCard
        if ([string]$disk.PartitionStyle -ne 'GPT' -or $disk.NumberOfPartitions -ne 0) {
            throw 'The selected disk is no longer an empty GPT disk.'
        }
        @("select disk $($disk.Number)", 'clean') |
            Set-Content -LiteralPath $commands -Encoding ASCII
        $diskpart = Join-Path $env:SystemRoot 'System32\diskpart.exe'
        $output = & $diskpart /s $commands
        if ($LASTEXITCODE -ne 0) {
            throw ('DiskPart clean failed: ' + ($output -join [Environment]::NewLine))
        }
    } finally {
        Remove-Item -LiteralPath $commands -Force
    }
}

$disk = Get-RefreshedCard
if ($disk.NumberOfPartitions -gt 0) {
    Clear-Disk -InputObject $disk -RemoveData -RemoveOEM -Confirm:$false |
        Out-Null
    $disk = Get-RefreshedCard
}

$convertError = $null
if ([string]$disk.PartitionStyle -eq 'GPT' -and $disk.NumberOfPartitions -eq 0) {
    try {
        Set-Disk -Path $disk.Path -PartitionStyle MBR | Out-Null
    } catch {
        $convertError = $_
    }
    $disk = Get-RefreshedCard
    if ([string]$disk.PartitionStyle -eq 'GPT' -and $disk.NumberOfPartitions -eq 0) {
        # Some USB readers reject direct conversion of an initialized disk.
        Clear-EmptyGptLayout
        $disk = Get-RefreshedCard
    }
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
    if ($convertError) {
        $state += ' Set-Disk: ' + $convertError.Exception.Message
    }
    if ($initializeError) {
        $state += ' Initialize-Disk: ' + $initializeError.Exception.Message
    }
    throw $state
}

$boot = New-Partition -InputObject $disk -Size $bootSize -Offset $bootOffset -MbrType FAT32 -IsActive -AssignDriveLetter
$disk = Get-CheckedCard
$data = New-Partition -InputObject $disk -UseMaximumSize -Offset $dataOffset -MbrType IFS -AssignDriveLetter
[void](Get-CheckedCard)
$bootVolume = Format-Volume -Partition $boot -FileSystem FAT32 -NewFileSystemLabel 'BOOT' -AllocationUnitSize 1024 -Force -Confirm:$false
[void](Get-CheckedCard)
$dataVolume = Format-Volume -Partition $data -FileSystem exFAT -NewFileSystemLabel 'DATA' -Force -Confirm:$false

$disk = Get-RefreshedCard
$parts = @(Get-Partition -DiskNumber $disk.Number | Sort-Object PartitionNumber)
if ([string]$disk.PartitionStyle -ne 'MBR' -or $parts.Count -ne 2) {
    throw 'Windows did not report exactly two MBR partitions.'
}
$boot, $data = $parts
$tail = [int64]$disk.Size - ([int64]$data.Offset + [int64]$data.Size)
if ($boot.PartitionNumber -ne 1 -or $boot.MbrType -ne 12 -or -not $boot.IsActive -or
    $boot.Size -ne $bootSize -or $boot.Offset -ne $bootOffset -or
    $data.PartitionNumber -ne 2 -or $data.MbrType -ne 7 -or $data.IsActive -or
    $data.Offset -ne $dataOffset -or $data.Size -le 0 -or $tail -lt 0 -or $tail -ge 1MB -or
    $bootVolume.FileSystem -ne 'FAT32' -or $bootVolume.FileSystemLabel -ne 'BOOT' -or
    $dataVolume.FileSystem -ne 'exFAT' -or $dataVolume.FileSystemLabel -ne 'DATA') {
    throw 'Windows did not report the expected FAT32 BOOT and exFAT DATA layout.'
}
$bootLetter = [string]$boot.DriveLetter
$dataLetter = [string]$data.DriveLetter
if ($bootLetter -cnotmatch '^[A-Z]$' -or $dataLetter -cnotmatch '^[A-Z]$' -or
    $bootLetter -eq $dataLetter -or [string]$bootVolume.DriveLetter -cne $bootLetter -or
    [string]$dataVolume.DriveLetter -cne $dataLetter) {
    throw 'Windows did not assign distinct drive letters to BOOT and DATA.'
}
@{ Boot = $bootLetter; Data = $dataLetter } | ConvertTo-Json -Compress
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


def display_windows_disk(disk):
    serial = str(disk.get("SerialNumber") or "").strip()
    return (f"{disk['Number']:>3}  {disk['FriendlyName']}  "
            f"{disk['BusType']}  {disk['Size'] / 1024**3:.2f} GiB  "
            f"{disk['PartitionStyle']}  {serial}")


def disk_number(value):
    value = value.strip()
    if not re.fullmatch(r"[0-9]{1,10}", value) or int(value) > 2147483647:
        raise argparse.ArgumentTypeError("Enter the physical disk number from the list.")
    return int(value)


def get_windows_disk(number):
    return storage(DISK_INFO, DISK_NUMBER=number)


def validate_windows_disk(disk):
    if any(disk[flag] for flag in PROTECTED_FLAGS):
        raise ValueError("The selected disk is a boot, system or clustered disk.")
    if disk["IsOffline"] or disk["IsReadOnly"] or not str(disk["Path"] or "").strip():
        raise ValueError("The selected disk is offline, write-protected, or has no path.")
    if (disk["BusType"] not in CARD_BUSES or disk["LogicalSectorSize"] != SECTOR_SIZE or
            not DATA_OFFSET < disk["Size"] <= MBR_MAX_SIZE):
        raise ValueError("Select a suitable SD/MMC/USB disk with 512-byte logical sectors.")
    if disk["PartitionStyle"] not in {"RAW", "MBR", "GPT"}:
        raise ValueError("Unsupported partition style.")


def confirm_format(target, description, dry_run):
    print(description)
    print("Plan: MBR, active FAT32 BOOT (128 MiB), exFAT DATA (remaining space).")
    if dry_run:
        print("Dry run complete. No changes were made.")
        return False

    print("ALL PARTITIONS and files on the selected disk will be lost.")
    confirmation = f"ERASE {target}"
    if input(f"Leave the card connected. Type {confirmation} to continue: ") != confirmation:
        print("Cancelled.")
        return False
    print("Formatting. Leave the microSD connected...", flush=True)
    return True


def protect_windows_sources(partitions):
    sources = (Path(__file__).resolve(), Path.cwd())
    for part in partitions:
        for mount in part["AccessPaths"] or ():
            if mount:
                root = mount.rstrip("\\").casefold() + "\\"
                if any((str(path).rstrip("\\").casefold() + "\\").startswith(root) for path in sources):
                    raise ValueError(f"Move the script and working directory off {mount} before erasing.")


def prepare_windows(args):
    number = args.disk_number
    if number is None:
        disks = storage(DISK_LIST)["Disks"]
        print("Disk  Name  Bus  Size  Partition style  Serial number")
        for disk in disks:
            if disk["BusType"] in CARD_BUSES:
                print(display_windows_disk(disk))
        if args.dry_run:
            print("Use --disk-number N --dry-run to preview one disk.")
            return
        number = disk_number(input("Enter the physical disk number of the microSD: "))

    snapshot = get_windows_disk(number)
    disk = snapshot["Disk"]
    validate_windows_disk(disk)
    protect_windows_sources(snapshot["Partitions"])

    if not args.dry_run and not ctypes.windll.shell32.IsUserAnAdmin():
        raise RuntimeError("Open Command Prompt or Windows Terminal as Administrator.")
    if not confirm_format(number, display_windows_disk(disk), args.dry_run):
        return

    expected = {field: disk[field] for field in IDENTITY_FIELDS}
    letters = storage(
        FORMAT_CARD, EXPECTED_DISK=json.dumps(expected), BOOT_SIZE=BOOT_SIZE, BOOT_OFFSET=BOOT_OFFSET
    )
    print(f"Ready: {letters['Boot']}: BOOT (FAT32), {letters['Data']}: DATA (exFAT).")


def linux_run(*args, script=None):
    result = subprocess.run(args, input=script, text=True, capture_output=True)
    if result.returncode:
        detail = result.stderr.strip() or result.stdout.strip()
        raise RuntimeError(f"{args[0]} failed ({result.returncode}): {detail}")
    return result.stdout


def linux_cards():
    result = linux_run(
        "lsblk", "--json", "--bytes", "--paths", "--output",
        "NAME,TYPE,SIZE,MODEL,SERIAL,TRAN,RO,LOG-SEC,MAJ:MIN,MOUNTPOINTS,PTTYPE",
    )
    return [
        disk for disk in json.loads(result)["blockdevices"]
        if disk["type"] == "disk" and disk["size"] and (
            disk["tran"] in {"usb", "mmc"} or re.fullmatch(r"/dev/mmcblk[0-9]+", disk["name"])
        )
    ]


def display_linux_disk(disk):
    label = disk["model"] or ""
    transport = disk["tran"] or "mmc"
    style = disk["pttype"] or "none"
    serial = disk["serial"] or ""
    return f"{disk['name']}  {label}  {transport}  {disk['size'] / 1024**3:.2f} GiB  {style}  {serial}"


def get_linux_card(path):
    for disk in linux_cards():
        if disk["name"] == path:
            if (disk["ro"] or disk["log-sec"] != SECTOR_SIZE or
                    not DATA_OFFSET < disk["size"] <= MBR_MAX_SIZE):
                raise ValueError("Select a writable SD/MMC/USB disk with 512-byte logical sectors.")
            return disk
    raise ValueError(f"{path} is not a whole SD/MMC/USB device from the list.")


def linux_identity(disk):
    # Linux assigns a new sequence number when a block device is re-created.
    diskseq_path = Path("/sys/dev/block") / disk["maj:min"] / "diskseq"
    try:
        diskseq = diskseq_path.read_text().strip()
    except FileNotFoundError:
        diskseq = None
    return tuple(disk[key] for key in ("name", "maj:min", "size", "model", "serial", "tran")) + (diskseq,)


def linux_mounts(disk):
    partitions = disk.get("children", [])
    if any(part["type"] != "part" or part.get("children") for part in partitions):
        raise ValueError("Deactivate disk mappings, RAID or LVM on the card before erasing.")

    sources = (Path(__file__).resolve(), Path.cwd())
    protected = {"/", "/boot", "/boot/efi", "/efi", "/usr", "/var", "/home", "/opt"}
    mounts = set()
    for device in (disk, *partitions):
        for mount in device["mountpoints"] or ():
            if not mount:
                continue
            path = Path(mount)
            if (mount in protected or not path.is_absolute() or
                    any(path == source or path in source.parents for source in sources)):
                raise ValueError(f"Cannot erase a card backing an in-use system, swap or source path: {mount}")
            mounts.add(mount)

    # Normal unmounts from deepest mount to parent. A busy filesystem stops the run.
    return sorted(mounts, key=lambda mount: (-len(Path(mount).parts), mount))


def linux_partition_script():
    return (
        "label: dos\nunit: sectors\n\n"
        f"start={BOOT_OFFSET // SECTOR_SIZE}, size={BOOT_SIZE // SECTOR_SIZE}, type=c, bootable\n"
        f"start={DATA_OFFSET // SECTOR_SIZE}, type=7\n"
    )


def linux_partition_nodes(disk):
    table = json.loads(linux_run("sfdisk", "--json", disk["name"]))["partitiontable"]
    parts = table["partitions"]
    if table["label"] != "dos" or len(parts) != 2:
        raise RuntimeError("Linux did not report exactly two MBR partitions.")
    boot, data = parts
    if (int(boot["type"], 16) != 12 or not boot.get("bootable") or
            boot["start"] * SECTOR_SIZE != BOOT_OFFSET or boot["size"] * SECTOR_SIZE != BOOT_SIZE or
            int(data["type"], 16) != 7 or data.get("bootable") or
            data["start"] * SECTOR_SIZE != DATA_OFFSET or data["size"] <= 0 or
            (data["start"] + data["size"]) * SECTOR_SIZE != disk["size"]):
        raise RuntimeError("Linux did not report the expected MBR BOOT and DATA layout.")
    return boot["node"], data["node"]


def block_device_exists(path):
    try:
        return stat.S_ISBLK(os.stat(path).st_mode)
    except FileNotFoundError:
        return False


def check_linux_volume(partition, filesystem, label, version=None):
    fields = dict(
        line.split("=", 1) for line in linux_run("blkid", "-p", "-o", "export", partition).splitlines()
        if "=" in line
    )
    if (fields.get("TYPE") != filesystem or fields.get("LABEL") != label or
            (version is not None and fields.get("VERSION") != version)):
        raise RuntimeError(f"{partition} did not report the expected {version or filesystem} {label} volume.")


def format_linux_card(disk, identity):
    path = disk["name"]

    def check_card():
        current = get_linux_card(path)
        if linux_identity(current) != identity:
            raise RuntimeError("The selected disk changed. Stop and check the card reader.")
        return current

    for mount in linux_mounts(check_card()):
        check_card()
        linux_run("umount", "--", mount)
    if linux_mounts(check_card()):
        raise RuntimeError("The card is still mounted. Unmount it and retry.")
    linux_run("sfdisk", "--lock=yes", "--wipe", "always", "--wipe-partitions", "always",
              path, script=linux_partition_script())
    boot, data = linux_partition_nodes(check_card())

    for attempt in range(20):
        if all(block_device_exists(node) for node in (boot, data)):
            break
        time.sleep(0.25)
    else:
        raise RuntimeError("Linux did not expose both partition devices after repartitioning.")

    for node, command in (
        (boot, ("mkfs.fat", "-F", "32", "-s", "2", "-n", "BOOT")),
        (data, ("mkfs.exfat", "-L", "DATA")),
    ):
        current = check_card()
        if node not in {part["name"] for part in current.get("children", [])} or linux_mounts(current):
            raise RuntimeError("The partition devices changed or the card was mounted during formatting.")
        linux_run(*command, node)

    check_linux_volume(boot, "vfat", "BOOT", "FAT32")
    check_linux_volume(data, "exfat", "DATA")
    return boot, data


def prepare_linux(args):
    device = args.device
    if device is None:
        disks = linux_cards()
        print("Device  Model  Bus  Size  Partition style  Serial number")
        for disk in disks:
            print(display_linux_disk(disk))
        if args.dry_run:
            print("Use --device /dev/DEVICE --dry-run to preview one disk.")
            return
        if not disks:
            raise RuntimeError("No SD/MMC/USB devices were found.")
        device = input("Enter the whole device of the microSD (for example, /dev/sdb): ").strip()
    path = os.path.realpath(device if device.startswith("/") else f"/dev/{device}")
    disk = get_linux_card(path)
    linux_mounts(disk)
    identity = linux_identity(disk)

    if not args.dry_run:
        if os.geteuid() != 0:
            raise RuntimeError("Run prepare_sd_card.sh with sudo.")
        required = ("sfdisk", "umount", "mkfs.fat", "mkfs.exfat", "blkid")
        missing = [name for name in required if not shutil.which(name)]
        if missing:
            raise RuntimeError(f"Missing Linux tools: {', '.join(missing)}. Install util-linux/fdisk, dosfstools and exfatprogs.")

    if not confirm_format(path, display_linux_disk(disk), args.dry_run):
        return
    boot, data = format_linux_card(disk, identity)
    print(f"Ready: {boot} BOOT (FAT32), {data} DATA (exFAT).")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    disk = parser.add_mutually_exclusive_group()
    disk.add_argument("--disk-number", type=disk_number, help="Windows physical disk number")
    disk.add_argument("--device", help="Linux whole device, e.g. /dev/sdb or /dev/mmcblk0")
    parser.add_argument("--dry-run", action="store_true", help="preview without changing the disk")
    args = parser.parse_args()

    try:
        if sys.platform == "win32":
            if args.device is not None:
                parser.error("Use --disk-number on Windows.")
            prepare_windows(args)
        elif sys.platform.startswith("linux"):
            if args.disk_number is not None:
                parser.error("Use --device on Linux.")
            prepare_linux(args)
        else:
            parser.error("This tool supports Windows and Linux.")
    except (OSError, ValueError, RuntimeError, argparse.ArgumentTypeError, KeyError) as error:
        print(f"Error: {error}", file=sys.stderr)
        return 1
    except (KeyboardInterrupt, EOFError):
        print("\nStopped. Check the card before retrying.", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
