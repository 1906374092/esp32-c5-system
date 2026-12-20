#!/usr/bin/env python3
"""Cross-compile a standalone ESP32-C5 application and sign its QAP1 container."""
import argparse
import os
import shutil
import struct
import subprocess
import tempfile
from io import BytesIO
from pathlib import Path

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from elftools.elf.elffile import ELFFile

SDK = Path(__file__).resolve().parent
WORK = SDK.parent.parent.parent / "work"
HEADER = struct.Struct("<4sBBBBII20s52s8x")
DEFAULT_KEY = WORK / "c5-elf-study/keys/qg-dev.pem"


def compiler():
    name = "riscv32-esp-elf-gcc"
    if cc := shutil.which(name):
        return Path(cc)
    tools = WORK / "esp-idf-tools/tools/riscv32-esp-elf"
    found = sorted(tools.glob("*/riscv32-esp-elf/bin/" + name))
    if len(found) != 1:
        raise ValueError("请先进入 ESP-IDF 环境，或用 --cc 指定 riscv32-esp-elf-gcc")
    return found[0]


def check_elf(raw):
    if not 0 < len(raw) <= 131072:
        raise ValueError("ELF 文件大小须在 1 至 131072 字节之间")
    elf = ELFFile(BytesIO(raw))
    if (elf.elfclass != 32 or not elf.little_endian or elf["e_machine"] != "EM_RISCV"
            or elf["e_type"] != "ET_DYN" or not elf["e_entry"]):
        raise ValueError("需要带入口的 RISC-V ELF32 动态模块")
    for section in elf.iter_sections():
        if section["sh_type"] in ("SHT_SYMTAB", "SHT_DYNSYM"):
            for symbol in section.iter_symbols():
                if symbol.name and symbol["st_shndx"] == "SHN_UNDEF":
                    raise ValueError("应用引用了未定义符号 " + symbol.name)
        if section["sh_type"] in ("SHT_RELA", "SHT_REL"):
            for rel in section.iter_relocations():
                # elf_loader 2.1.0, src/arch/esp_elf_riscv.c
                if not rel.is_RELA() or rel["r_info_type"] not in (0, 1, 3, 5):
                    raise ValueError(f"不支持的重定位类型 {rel['r_info_type']}")
    spans = [(s["p_vaddr"], s["p_vaddr"] + s["p_memsz"])
             for s in elf.iter_segments(type="PT_LOAD")]
    if not spans:
        raise ValueError("ELF 中没有可加载段")
    size = max(end for _, end in spans) - min(start for start, _ in spans)
    if not 0 < size <= 256 * 1024:
        raise ValueError("ELF 可加载段跨度须在 1 至 262144 字节之间")
    return size


def build(sources, cc, *, services=False, pulse=False, control=False):
    if control and pulse:
        raise ValueError("请选择 --control 或 --pulse 中的一种")
    with tempfile.TemporaryDirectory(prefix="qg-app-") as tmp:
        out = Path(tmp) / "app.elf"
        subprocess.run([
            cc, "-std=c11", "-march=rv32imac_zicsr_zifencei", "-mabi=ilp32",
            *(["-DQG_REQUIRE_SERVICES=1"] if services or pulse or control else []),
            *(["-DQG_REQUIRE_PULSE=1"] if pulse else []),
            *(["-DQG_REQUIRE_CONTROL=1"] if control else []),
            "-Os", "-Wall", "-Wextra", "-Werror", "-fPIC", "-fvisibility=hidden",
            "-ffreestanding", "-fno-builtin", "-ffunction-sections", "-fdata-sections",
            "-nostartfiles", "-nostdlib", "-shared",
            "-Wl,-Bsymbolic,--gc-sections,--no-undefined,--exclude-libs,ALL,-e,app_main,-s",
            "-I", SDK, SDK / "entry.c", *sources, "-lgcc", "-o", out
        ], cwd=tmp, check=True)
        return out.read_bytes()


def field(text, limit):
    if not text.strip() or not text.isprintable() or "|" in text or len(text.encode()) > limit:
        raise ValueError(f"名称和简介须为可见文字，禁止竖线，当前字段限 {limit} 个 UTF-8 字节")
    return text.encode()


def package(raw, app_id, version, name, description, keyfile, *, services=False, pulse=False, control=False):
    if not 10 <= app_id <= 31 or not 1 <= version <= 0xffffffff or name == "设置":
        raise ValueError("应用编号、版本号或名称无效")
    if control and (app_id != 15 or pulse):
        raise ValueError("Mac 控制能力仅分配给 15 号应用，且不能与 --pulse 混用")
    flags = 5 if control else 3 if pulse else int(services)
    header = HEADER.pack(b"QAP1", 1, app_id, 5, flags, version, len(raw),
                         field(name, 18), field(description, 51))
    if os.name == "posix" and keyfile.stat().st_mode & 0o077:
        raise ValueError("请将开发密钥的文件权限设为 600")
    private = serialization.load_pem_private_key(keyfile.read_bytes(), password=None)
    public = serialization.load_der_public_key((SDK / "qg_dev_pub.der").read_bytes())
    if (not isinstance(private, ec.EllipticCurvePrivateKey)
            or not isinstance(private.curve, ec.SECP256R1)
            or private.public_key() != public):
        raise ValueError("签名密钥与 SDK 的 P-256 公钥不匹配")
    payload = header + raw
    signature = private.sign(payload, ec.ECDSA(hashes.SHA256(), deterministic_signing=True))
    public.verify(signature, payload, ec.ECDSA(hashes.SHA256()))
    return payload + signature


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("sources", nargs="+", type=Path)
    parser.add_argument("--id", type=int, required=True)
    parser.add_argument("--version", type=int, required=True)
    parser.add_argument("--name", required=True)
    parser.add_argument("--description", required=True)
    parser.add_argument("--key", type=Path, default=DEFAULT_KEY)
    parser.add_argument("--cc", type=Path)
    parser.add_argument("--services", action="store_true", help="需要栖光 0.9.0 起提供的异步服务接口")
    parser.add_argument("--pulse", action="store_true", help="需要栖光 0.15.0 的伴侣数据和图表接口，包含 --services")
    parser.add_argument("--control", action="store_true", help="Mac 控制应用的授权操作及交互接口，包含 --services")
    parser.add_argument("-o", "--out", type=Path, required=True)
    args = parser.parse_args()
    try:
        if args.out.suffix != ".qapp":
            raise ValueError("输出文件须以 .qapp 结尾")
        raw = build([src.resolve(strict=True) for src in args.sources],
                    args.cc.resolve() if args.cc else compiler(), services=args.services, pulse=args.pulse, control=args.control)
        span = check_elf(raw)
        data = package(raw, args.id, args.version, args.name, args.description, args.key,
                       services=args.services, pulse=args.pulse, control=args.control)
        args.out.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=args.out.parent) as tmp:
            path = Path(tmp) / args.out.name
            path.write_bytes(data)
            path.replace(args.out)
    except (OSError, ValueError, subprocess.CalledProcessError) as exc:
        parser.error(str(exc))
    print(f"{args.out}  id={args.id} v={args.version} ELF={len(raw)} B "
          f"load_span={span} B QAP1={len(data)} B")


if __name__ == "__main__":
    main()
