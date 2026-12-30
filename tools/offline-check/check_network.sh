#!/usr/bin/env bash
# 在无网络命名空间的沙箱中运行测试，验证零网络依赖（Linux）
set -euo pipefail

BIN_DIR="${1:-build/dev}"
BINARIES=(
  "${BIN_DIR}/tools/asterc/asterc"
  "${BIN_DIR}/tools/astersync/aster-sync"
  "${BIN_DIR}/tests/aster_unit_tests"
)
SYNC_BIN="${BIN_DIR}/tools/astersync/aster-sync"

for f in "${BINARIES[@]}"; do
  [[ -x "$f" ]] || { echo "缺少可执行文件: $f" >&2; exit 1; }
done

if ! command -v unshare >/dev/null 2>&1; then
  echo "unshare 不可用，跳过网络命名空间验证" >&2
  exit 0
fi

if ! unshare -n true 2>/dev/null; then
  echo "当前环境不允许创建网络命名空间（容器权限不足），跳过" >&2
  exit 0
fi

echo "[offline-audit] 运行于无网络命名空间 (unshare -n)"
unshare -n "${BINARIES[0]}" offline-check
unshare -n "${BINARIES[0]}" info
unshare -n "${SYNC_BIN}" self-check
unshare -n "${SYNC_BIN}" egress-check
unshare -n "${SYNC_BIN}" trust-check
unshare -n "${SYNC_BIN}" session-check
unshare -n "${SYNC_BIN}" http-check
unshare -n "${SYNC_BIN}" lan-check
unshare -n "${SYNC_BIN}" lan-interfaces
unshare -n "${SYNC_BIN}" tls-contract > /dev/null
unshare -n "${SYNC_BIN}" oob-contract > /dev/null
unshare -n "${BINARIES[2]}"
python3 tools/offline-check/check_symbols.py \
  --class-file "${BIN_DIR}/offline-targets.json" --allow-local "${BINARIES[@]}"
echo "[offline-audit] 全部通过"
