"""Pack an AM335x ELF as a ROM MLO or as a DDR application APP.BIN."""
import argparse
from pathlib import Path
import struct
import subprocess
import tempfile
import zlib

APP_ADDRESS = 0x80000000
APP_MAX_SIZE = 16 * 1024 * 1024
MLO_ADDRESS = 0x402F0400
MLO_MAX_SIZE = 0x1F800


def pack(elf: Path, output: Path, objcopy: str, *, mlo: bool = False) -> None:
    address, max_size = (MLO_ADDRESS, MLO_MAX_SIZE) if mlo else (APP_ADDRESS, APP_MAX_SIZE)
    with elf.open("rb") as source:
        header = source.read(52)
    if len(header) != 52 or header[:7] != b"\x7fELF\x01\x01\x01":
        raise ValueError("expected a little-endian ELF32 file")
    kind, machine, _, entry = struct.unpack_from("<HHII", header, 16)
    if kind != 2 or machine != 40 or entry != address:
        raise ValueError(f"expected an ARM executable with Entry at 0x{address:08x}")

    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        raw = Path(tmp) / "app.bin"
        subprocess.run([objcopy, "-O", "binary", str(elf), str(raw)], check=True)
        size = raw.stat().st_size
        if not 4 <= size <= max_size:
            raise ValueError(f"binary size {size} is outside the limits for {output.name}")
        payload = raw.read_bytes()
        if mlo:
            image_header = struct.pack("<II", size, address)
        else:
            image_header = struct.pack("<4sII", b"APP1", size, zlib.crc32(payload))
        packed = Path(tmp) / "image"
        packed.write_bytes(image_header + payload)
        packed.replace(output)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("objcopy")
    parser.add_argument("--mlo", action="store_true", help="generate the AM335x ROM boot image")
    args = parser.parse_args()
    try:
        pack(args.elf, args.output, args.objcopy, mlo=args.mlo)
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{args.output.name}: {error}\n")
