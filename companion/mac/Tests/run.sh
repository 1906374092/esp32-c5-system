#!/bin/bash
# No board or user Codex data. Provide a writable scratch directory and Python with cryptography.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"
d=$(cd "$1" && pwd)
py=${PYTHON:-python3}
cd "$src"
flags=(-module-cache-path "$d/cache" -parse-as-library Metrics.swift Channel.swift Session.swift ControlWire.swift OutputAudio.swift ControlBridge.swift)
xcrun swiftc "${flags[@]}" Tests/Checks.swift -o "$d/checks"
"$d/checks" "$d"
xcrun swiftc -D QG_PTY_TEST "${flags[@]}" Bench.swift CodexStats.swift Tests/CLI.swift -o "$d/pty-check"
"$py" Tests/pty.py "$d/pty-check" "$d"
"$py" Tests/loopback.py "$d/pty-check" "$d"
"$py" -B Tests/commands.py "$d/pty-check" "$d"
"$py" -B Tests/live.py "$d/pty-check" "$d"
"$py" -B Tests/routes.py "$d/pty-check" "$d"
"$py" -B Tests/push.py "$d/pty-check" "$d"
