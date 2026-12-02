#!/usr/bin/env bash
# The test of tool_station.py (test_tool_station.py: python3 alone, no pyserial). Run by the `test` job of the CI;
# runs from any directory.
set -euo pipefail
HERE=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
python3 "$HERE/test_tool_station.py"
