#!/usr/bin/env python3
"""Guard the current Linux storage frontier against RAM-backed overclaims."""

from __future__ import annotations

import hashlib
import pathlib
import re
import sys


EXPECTED_CONFIG_SHA256 = (
    "5dfc1dec7885ea79d1c6ca14262f7ff305d02ac37e74f01ee260cdd7317082ab"
)


def require(condition: bool, message: str) -> None:
    if not condition:
        raise SystemExit(f"FAIL storage frontier: {message}")


def function_body(source: str, signature: str) -> str:
    start = source.find(signature)
    require(start >= 0, f"missing function {signature}")
    opening = source.find("{", start)
    require(opening >= 0, f"missing body for {signature}")
    depth = 0
    for index in range(opening, len(source)):
        if source[index] == "{":
            depth += 1
        elif source[index] == "}":
            depth -= 1
            if depth == 0:
                return source[opening + 1 : index]
    raise SystemExit(f"FAIL storage frontier: unterminated {signature}")


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit("usage: test_riscv_linux_storage_frontier.py REPO_ROOT LINUX_CONFIG")

    repo = pathlib.Path(sys.argv[1]).resolve()
    config_path = pathlib.Path(sys.argv[2]).resolve()
    config_bytes = config_path.read_bytes()
    config_hash = hashlib.sha256(config_bytes).hexdigest()
    require(config_hash == EXPECTED_CONFIG_SHA256, "pinned Linux config hash changed")
    config = config_bytes.decode("utf-8")
    require("# CONFIG_BLOCK is not set" in config, "pinned Linux block layer is no longer disabled")
    require("CONFIG_BLK_DEV_INITRD=y" in config, "expected initramfs support is missing")
    require(
        re.search(r"^CONFIG_VIRTIO_BLK(?:_.*)?=", config, re.MULTILINE) is None,
        "a virtio block driver is enabled; revisit the frontier result",
    )

    header = (repo / "include/riscv_cpu.h").read_text(encoding="utf-8")
    require(
        "enum class MachineMmioDevice : uint8_t { Uart, Plic, Timer };" in header,
        "RISC-V machine MMIO device inventory changed",
    )
    cpu_source = (repo / "src/riscv/riscv_cpu.cpp").read_text(encoding="utf-8")
    for name in ("readPhysicalRaw", "writePhysicalRaw"):
        body = function_body(cpu_source, f"RV64CPU::{name}(")
        for endpoint in ("Plic", "Uart", "Timer"):
            require(f"{endpoint.lower()}" in body.lower(), f"{name} lost the {endpoint} endpoint")
        require("block" not in body.lower(), f"{name} gained a block endpoint")
        require("dma" not in body.lower(), f"{name} gained a DMA path")

    riscv_sources = list((repo / "src/riscv").rglob("*.cpp")) + list(
        (repo / "src/riscv").rglob("*.h")
    )
    storage_names = ("VirtualBlockDevice", "RawDiskDevice", "IStorageDevice", "attachStorage")
    for source_path in riscv_sources:
        source = source_path.read_text(encoding="utf-8", errors="replace")
        require(
            not any(name in source for name in storage_names),
            f"RISC-V execution source references host storage API: {source_path}",
        )

    dts = (repo / "tests/fixtures/riscv_linux_image/platform.dts").read_text(encoding="utf-8")
    for absent in ("virtio", "mmc", "sdhci", "nvme", "sata", "scsi", "pci-host"):
        require(absent not in dts.lower(), f"platform FDT source advertises {absent}")
    require('compatible = "riscv,aclint-mtimer";' in dts, "ACLINT timer node missing")
    require('compatible = "sifive,plic-1.0.0", "riscv,plic0";' in dts, "PLIC node missing")
    require(dts.count('compatible = "ns16550a", "ns16550";') == 2, "expected two UART nodes")

    cmake = (repo / "CMakeLists.txt").read_text(encoding="utf-8")
    start = cmake.find("add_test(NAME RiscVLinuxFileMetadataTests")
    end = cmake.find("add_test(NAME RiscVLinuxMetadataFixtureContractTests", start)
    require(start >= 0 and end > start, "RISCV-35 Linux harness test block missing")
    harness = cmake[start:end]
    require("initramfs.cpio" in harness, "Linux harness no longer receives its initramfs")
    require(".img" not in harness.lower() and "disk" not in harness.lower(), "Linux harness gained a disk image")

    print(
        "PASS storage frontier: CONFIG_BLOCK disabled; initramfs-only harness; "
        "RISC-V MMIO endpoints are UART, PLIC, and timer; no guest block device"
    )


if __name__ == "__main__":
    main()
