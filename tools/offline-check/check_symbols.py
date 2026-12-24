#!/usr/bin/env python3
"""构建期离线符号审计（P1：离线是构建产物）。

扫描指定二进制的未定义符号，若出现网络 API 则失败退出。
用法: check_symbols.py <binary> [binary ...]
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

FORBIDDEN = [
    r"\bsocket\b", r"\bconnect\b", r"\bbind\b", r"\blisten\b", r"\baccept\b",
    r"\bsendto\b", r"\brecvfrom\b", r"\bgetaddrinfo\b", r"\bgethostbyname\b",
    r"\bcurl_easy_\w+\b", r"\bQtNetwork\b", r"\bWSAStartup\b",
]
PATTERNS = [re.compile(p) for p in FORBIDDEN]


def audit(binary: Path) -> list[str]:
    if not binary.exists():
        return [f"{binary}: 文件不存在"]
    try:
        out = subprocess.check_output(["nm", "-u", str(binary)], text=True, stderr=subprocess.DEVNULL)
    except (OSError, subprocess.CalledProcessError) as exc:
        return [f"{binary}: nm 执行失败 ({exc})"]
    hits: list[str] = []
    for line in out.splitlines():
        symbol = line.split()[-1] if line.split() else ""
        for pat in PATTERNS:
            if pat.search(symbol):
                hits.append(f"{binary.name}: 禁止的网络符号 {symbol}")
    return hits


def main() -> int:
    targets = [Path(p) for p in sys.argv[1:]]
    if not targets:
        print("用法: check_symbols.py <binary> [binary ...]", file=sys.stderr)
        return 2
    violations: list[str] = []
    for target in targets:
        violations.extend(audit(target))
    if violations:
        print("离线符号审计失败：")
        for v in violations:
            print("  -", v)
        return 1
    print(f"离线符号审计通过：{len(targets)} 个二进制，0 个网络符号")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
