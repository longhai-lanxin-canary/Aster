#!/usr/bin/env python3
"""构建期离线符号审计（ADR-009 / ADR-013：离线是构建产物）。

CORE 类目标（文档核心）永久禁止任何网络符号；SYNC 类目标（aster-sync）从 S1 起
仅允许「本地链路 API」白名单，S0 阶段白名单为空，因此两类审计口径相同。

用法:
  check_symbols.py <binary> [binary ...]
  check_symbols.py --class-file build/offline-targets.json <binary> [binary ...]
  check_symbols.py --allow-local <binary> [binary ...]
"""

from __future__ import annotations

import argparse
import json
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

# ADR-017: 平台原生 TLS / 密钥库库符号（系统 OpenSSL、Schannel、Security.framework 等）
# 只允许出现在 SYNC 分类目标（aster-sync）。文档 CORE 目标必须保持「零 TLS 符号」。
TLS_FORBIDDEN = [
    r"^(?:SSL|TLS|X509|EVP|BIO|PEM|RAND|CRYPTO|OPENSSL|OSSL|ASN1|ERR|OBJ|EC|BN|HMAC|PKCS5|PKCS12|SECRET)_",
    r"^(?:i2d|d2i)_",
]
TLS_PATTERNS = [re.compile(p) for p in TLS_FORBIDDEN]

# S3 起仅允许 SYNC 分类目标（aster-sync）使用下列本地链路 API；ADR-017 起同一目标
# 还可以使用 TLS_PATTERNS 所列 SSL / 证书栈符号。
# 白名单按目标精确匹配：CORE 目标（文档核心 + aster_sync_core）永远执行严格扫描。
# 任何新增符号都要在此登记并说明用途，禁止整类放行。
SYNC_LOCAL_ALLOWLIST: list[str] = [
    "socket", "connect", "bind", "listen", "accept", "send", "recv",
    "sendto", "recvfrom", "setsockopt", "getsockopt", "getsockname", "getpeername",
    "shutdown", "closesocket", "WSAStartup", "WSACleanup", "WSAGetLastError",
    "htons", "htonl", "ntohs", "ntohl",
]


def audit(binary: Path, allow_local: bool, sync_names: set[str]) -> list[str]:
    if not binary.exists():
        return [f"{binary}: 文件不存在"]
    try:
        out = subprocess.check_output(
            ["nm", "-u", str(binary)], text=True, stderr=subprocess.DEVNULL
        )
    except (OSError, subprocess.CalledProcessError) as exc:
        return [f"{binary}: nm 执行失败 ({exc})"]
    hits: list[str] = []
    is_sync = allow_local and binary.stem in sync_names
    for line in out.splitlines():
        symbol = line.split()[-1] if line.split() else ""
        base = symbol.split("@", 1)[0]   # ELF 版本后缀，如 socket@GLIBC_2.2.5
        if not (is_sync and any(re.fullmatch(p, base) for p in SYNC_LOCAL_ALLOWLIST)):
            for pat in PATTERNS:
                if pat.search(symbol):
                    hits.append(f"{binary.name}: 禁止的网络符号 {symbol}")
        if is_sync and any(pat.match(base) for pat in TLS_PATTERNS):
            continue
        for pat in TLS_PATTERNS:
            if pat.match(base):
                hits.append(f"{binary.name}: 禁止的 TLS 符号 {symbol}（仅 SYNC 目标可用）")
                break
    return hits


def main() -> int:
    ap = argparse.ArgumentParser(description="Aster 离线符号审计")
    ap.add_argument("binaries", nargs="*", help="待扫描的二进制/静态库")
    ap.add_argument("--class-file", help="CMake 生成的目标分类清单 JSON")
    ap.add_argument("--allow-local", action="store_true",
                    help="仅对 --class-file 中 SYNC 分类目标启用本地链路白名单")
    args = ap.parse_args()

    if args.allow_local and not args.class_file:
        print("--allow-local 必须配合 --class-file 使用，避免无分类放宽", file=sys.stderr)
        return 2

    sync_names: set[str] = set()
    if args.class_file:
        path = Path(args.class_file)
        if not path.exists():
            print(f"分类清单不存在: {path}", file=sys.stderr)
            return 2
        manifest = json.loads(path.read_text(encoding="utf-8"))
        core = manifest.get("core", [])
        sync = manifest.get("sync", [])
        for name in sync:
            sync_names.add(name)
            sync_names.add(name.replace("_", "-"))
        print(f"目标分类: CORE={len(core)} SYNC={len(sync)} "
              f"(本地链路白名单={len(SYNC_LOCAL_ALLOWLIST)}, TLS 白名单={len(TLS_PATTERNS)}, "
              f"仅对 SYNC 生效)")
        if not core:
            print("分类清单缺少 CORE 目标", file=sys.stderr)
            return 2

    targets = [Path(p) for p in args.binaries]
    if not targets:
        print("用法: check_symbols.py [--class-file ...] <binary> [binary ...]", file=sys.stderr)
        return 2
    violations: list[str] = []
    for target in targets:
        violations.extend(audit(target, args.allow_local, sync_names))
    if violations:
        print("离线符号审计失败：")
        for v in violations:
            print("  -", v)
        return 1
    scope = "CORE 严格 / SYNC 本地链路白名单" if args.allow_local else "全部严格"
    print(f"离线符号审计通过：{len(targets)} 个二进制，0 个网络符号，0 个非法 TLS 符号（{scope}）")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
