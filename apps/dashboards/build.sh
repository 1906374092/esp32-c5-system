#!/bin/sh
# Run from any directory with an ESP-IDF Python interpreter in PYTHON.
set -eu
cd "$(dirname "$0")"
py=${PYTHON:-python3}
"$py" ../../sdk/build_app.py mac.c --id 13 --name 'Mac 状态' --version 1 \
  --description '处理器、内存、网络与磁盘' --pulse -o 13.qapp "$@"
"$py" ../../sdk/build_app.py codex.c --id 14 --name Codex --version 1 \
  --description '输出速度、任务状态和账户额度' --pulse -o 14.qapp "$@"
