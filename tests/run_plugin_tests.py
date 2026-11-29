#!/usr/bin/env python3
"""Run the XPlugins test suite without starting the game."""

from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]


def main() -> int:
    node = shutil.which("node")
    if node is None:
        print("node was not found; install Node.js 20 or newer.", file=sys.stderr)
        return 1

    test_files = sorted((ROOT / "tests" / "plugins").glob("*.test.mjs"))
    if not test_files:
        print("no plugin test files were found.", file=sys.stderr)
        return 1

    commands = (
        [sys.executable, str(ROOT / "tests" / "test_gen_game_symbols.py")],
        [node, "--check", str(ROOT / "plugins" / "performance" / "main.js")],
        [node, "--check", str(ROOT / "sdk" / "plugins" / "template" / "main.js")],
        [node, "--test", "--test-reporter=spec", *(str(path) for path in test_files)],
    )
    for command in commands:
        print("> " + " ".join(command), flush=True)
        result = subprocess.run(command, cwd=ROOT, check=False)
        if result.returncode != 0:
            return result.returncode
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
