#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."

xmake f -m release -y "$@"
xmake -y
