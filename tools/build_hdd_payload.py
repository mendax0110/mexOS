#!/usr/bin/env python3
"""Build the BIOS HDD installation payload for mexOS."""

from __future__ import annotations

import argparse
import struct
import subprocess
from collections.abc import Sequence
from dataclasses import dataclass
from pathlib import Path

SECTOR_SIZE = 512
CORE_SECTOR_LIMIT = 2048


@dataclass(frozen=True)
class Options:
    grub_mkimage: str
    grub_dir: Path
    objcopy: str
    linker: str
    kernel: Path
    text_kernel: Path
    output_dir: Path


def parse_args(argv: Sequence[str] | None = None) -> Options:
    """
    Parse command-line arguments and return the payload build options.
    :param argv: The list of command-line arguments to parse. If None, defaults to sys.argv[1:].
    :return: An Options object containing the parsed arguments.
    """
    parser = argparse.ArgumentParser(
        description="Build the BIOS HDD installation payload for mexOS."
    )
    parser.add_argument("--grub-mkimage", required=True)
    parser.add_argument("--grub-dir", required=True, type=Path)
    parser.add_argument("--objcopy", required=True)
    parser.add_argument("--linker", required=True)
    parser.add_argument("--kernel", required=True, type=Path)
    parser.add_argument("--text-kernel", required=True, type=Path)
    parser.add_argument("--output-dir", required=True, type=Path)
    args = parser.parse_args(argv)

    return Options(
        grub_mkimage=args.grub_mkimage,
        grub_dir=args.grub_dir,
        objcopy=args.objcopy,
        linker=args.linker,
        kernel=args.kernel,
        text_kernel=args.text_kernel,
        output_dir=args.output_dir,
    )


def run(command: Sequence[str], cwd: Path) -> None:
    """
    Run a command in a subprocess, raising an exception if it fails.
    :param command: The command to run as a list of strings.
    :param cwd: The working directory in which to run the command.
    :return: A None
    """
    subprocess.run(command, check=True, cwd=cwd)


def build_payload(options: Options) -> None:
    """
    Build GRUB images and convert them and the kernel into linker objects.
    :param options: The Options object containing the build parameters.
    :return: A None
    """
    output = options.output_dir
    output.mkdir(parents=True, exist_ok=True)
    boot = output / "installer_boot.img"
    core = output / "installer_core.img"
    kernel = output / "installer_kernel.elf"
    text_kernel = output / "installer_text_kernel.elf"
    config = output / "installer_grub.cfg"

    boot.write_bytes((options.grub_dir / "boot.img").read_bytes())
    kernel.write_bytes(options.kernel.read_bytes())
    text_kernel.write_bytes(options.text_kernel.read_bytes())
    config.write_text("insmod normal\nnormal\n", encoding="utf-8")

    run(
        [
            options.grub_mkimage,
            "-O",
            "i386-pc",
            "-d",
            str(options.grub_dir),
            "-p",
            "(hd0,msdos1)",
            "-c",
            str(config),
            "-o",
            str(core),
            "biosdisk",
            "part_msdos",
            "fat",
            "normal",
            "multiboot",
        ],
        cwd=output,
    )

    core_data = bytearray(core.read_bytes())
    sectors = (len(core_data) + SECTOR_SIZE - 1) // SECTOR_SIZE
    if sectors < 2 or sectors > CORE_SECTOR_LIMIT:
        raise RuntimeError(
            f"GRUB core image needs {sectors} sectors; expected 2.."
            f"{CORE_SECTOR_LIMIT}"
        )
    struct.pack_into("<I", core_data, 0x1F4, 2)
    struct.pack_into("<I", core_data, 0x1F8, 0)
    struct.pack_into("<H", core_data, 0x1FC, sectors - 1)
    core_data.extend(bytes(sectors * SECTOR_SIZE - len(core_data)))
    core.write_bytes(core_data)

    payload_objects = (
        (boot, output / "hdd_boot_payload.o"),
        (core, output / "hdd_core_payload.o"),
        (kernel, output / "hdd_kernel_payload.o"),
        (text_kernel, output / "hdd_text_kernel_payload.o"),
    )
    for source, target in payload_objects:
        run(
            [
                options.objcopy,
                "-I",
                "binary",
                "-O",
                "elf32-i386",
                "-B",
                "i386",
                "--rename-section",
                ".data=.rodata,alloc,load,readonly,data,contents",
                source.name,
                target.name,
            ],
            cwd=output,
        )

    run(
        [
            options.linker,
            "-m",
            "elf_i386",
            "-r",
            "-o",
            "hdd_installer_payload.o",
            "hdd_boot_payload.o",
            "hdd_core_payload.o",
            "hdd_kernel_payload.o",
            "hdd_text_kernel_payload.o",
        ],
        cwd=output,
    )


def main(argv: Sequence[str] | None = None) -> None:
    """
    Parse options and build the HDD installation payload.
    :param argv: The list of command-line arguments to parse. If None, defaults to sys.argv[1:].
    :return: A None
    """
    build_payload(parse_args(argv))


if __name__ == "__main__":
    main()
