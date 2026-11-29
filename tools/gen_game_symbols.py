#!/usr/bin/env python3
"""从 plugin-sdk 的地址表生成游戏 exe 的函数符号表（RVA -> 名称）。

plugin-sdk 的函数地址有两种写法：
  int addrof(CFoo::Bar) = ADDRESS_BY_VERSION(0x434B90, ...);
  // Converted from thiscall void CFoo::Bar(void) 0x434B90

生成的文件每行形如 `0x34B90 COnscreenTimer::Process`，RVA 相对镜像基址
（GTA III/VC/SA 均为 0x400000）。XBase::Log 启动后按模块名加载同目录或
`<XBase>/symbols/` 下的 `<模块名>.sym`，把栈地址还原成真实函数名。
"""

from __future__ import annotations

import argparse
import re
from pathlib import Path

IMAGE_BASE = 0x400000

ADDROF = re.compile(r"addrof\((.+?)\)\s*=\s*ADDRESS_BY_VERSION\(\s*0x([0-9A-Fa-f]+)")
CONVERTED = re.compile(
    r"//\s*Converted from[^\n]*?([A-Za-z_][A-Za-z0-9_:]*)\s*\([^\n]*?\)\s*0x([0-9A-Fa-f]{4,8})\s*$"
)


def collect(source_root: Path) -> dict[int, str]:
    symbols: dict[int, str] = {}
    for path in sorted(source_root.rglob("*.cpp")):
        try:
            text = path.read_text(encoding="latin1")
        except OSError:
            continue
        for line in text.splitlines():
            match = ADDROF.search(line)
            if match:
                symbols[int(match.group(2), 16)] = match.group(1).strip()
                continue
            match = CONVERTED.search(line)
            if match:
                symbols[int(match.group(2), 16)] = match.group(1).strip()
    return symbols


def write_symbols(symbols: dict[int, str], output: Path) -> int:
    output.parent.mkdir(parents=True, exist_ok=True)
    rows = []
    for va in sorted(symbols):
        rva = va - IMAGE_BASE
        if rva < 0:
            continue
        rows.append(f"0x{rva:X}\t{symbols[va]}")
    output.write_text("\n".join(rows) + ("\n" if rows else ""), encoding="utf-8")
    return len(rows)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--plugin-sdk", required=True)
    parser.add_argument("--output", required=True)
    args = parser.parse_args()

    sdk = Path(args.plugin_sdk)
    out = Path(args.output)
    games = {
        "plugin_vc/game_vc": "gta-vc.exe.sym",
        "plugin_III/game_III": "gta3.exe.sym",
        "plugin_sa/game_sa": "gta_sa.exe.sym",
    }
    for relative, filename in games.items():
        source = sdk / relative
        if not source.is_dir():
            print(f"[skip] {source} not found")
            continue
        symbols = collect(source)
        count = write_symbols(symbols, out / filename)
        print(f"[ok] {filename}: {count} symbols")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
