#!/usr/bin/env python3
"""验证 plugin-sdk 地址表能生成 XBase 日志使用的 `.sym` 文件。"""

from __future__ import annotations

import importlib.util
import tempfile
import unittest
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
GENERATOR = ROOT / "tools" / "gen_game_symbols.py"


def load_generator():
    spec = importlib.util.spec_from_file_location("gen_game_symbols", GENERATOR)
    if spec is None or spec.loader is None:
        raise RuntimeError("无法加载符号生成器")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class GameSymbolGeneratorTest(unittest.TestCase):
    def test_collects_addrof_and_converted_comments(self):
        generator = load_generator()
        with tempfile.TemporaryDirectory() as temporary:
            source = Path(temporary) / "plugin_vc" / "game_vc"
            source.mkdir(parents=True)
            (source / "sample.cpp").write_text(
                "\n".join(
                    [
                        "int addrof(COnscreenTimer::Process) = "
                        "ADDRESS_BY_VERSION(0x434B90, 0x434B90);",
                        "// Converted from thiscall void CCarAI::UpdateCarAI(void) 0x419E80",
                    ]
                ),
                encoding="latin1",
            )
            symbols = generator.collect(source)
            self.assertEqual(symbols[0x434B90], "COnscreenTimer::Process")
            self.assertEqual(symbols[0x419E80], "CCarAI::UpdateCarAI")

            output = Path(temporary) / "symbols"
            count = generator.write_symbols(symbols, output / "gta-vc.exe.sym")
            self.assertEqual(count, 2)
            self.assertEqual(
                (output / "gta-vc.exe.sym").read_text(encoding="utf-8").splitlines(),
                [
                    "0x19E80\tCCarAI::UpdateCarAI",
                    "0x34B90\tCOnscreenTimer::Process",
                ],
            )

    def test_real_plugin_sdk_contains_known_vice_city_symbols(self):
        sdk = ROOT.parent / "plugin-sdk" / "plugin_vc" / "game_vc"
        if not sdk.is_dir():
            self.skipTest("plugin-sdk 不在工作区")
        generator = load_generator()
        symbols = generator.collect(sdk)
        self.assertEqual(symbols.get(0x434B90), "COnscreenTimer::Process")
        self.assertEqual(symbols.get(0x419E80), "CCarAI::UpdateCarAI")
        self.assertEqual(symbols.get(0x550D46 - 0xD6), "CFont::GetNumberLines")
        self.assertGreater(len(symbols), 1000)


if __name__ == "__main__":
    unittest.main()
