#!/bin/sh
set -eu
cd "$(dirname "$0")"
"${PYTHON:-python3}" ../../sdk/build_app.py control.c --id 15 --name 'Mac 控制' --version 1 \
  --description '常用、影音与会议快捷键' --control -o 15.qapp "$@"
