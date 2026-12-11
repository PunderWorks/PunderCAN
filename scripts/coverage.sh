#!/usr/bin/env bash
# coverage.sh — run the native unit tests instrumented for gcov and generate
# a line/function/branch coverage report for the library's own code in src/.
# Generated code (src/dronecan/), the hardware adapters (src/punder_can/esp32/,
# compiled only for their MCU) and test/ are excluded.
#
# Usage:
#   scripts/coverage.sh                  # HTML report + terminal summary in coverage/
#   scripts/coverage.sh --fail-under 80  # also exit non-zero if line coverage drops below 80%
#
# Requires gcovr (pip install gcovr). Uses env:native-coverage (platformio.ini),
# which is env:native plus --coverage instrumentation (scripts/coverage_flags.py).
set -euo pipefail

cd "$(dirname "$0")/.."

fail_under=""
if [[ "${1:-}" == "--fail-under" ]]; then
    fail_under="$2"
fi

if ! command -v gcovr >/dev/null 2>&1; then
    echo "gcovr not found — install with: pip install gcovr" >&2
    exit 1
fi

rm -rf .pio/build/native-coverage coverage
pio test -e native-coverage

mkdir -p coverage
gcovr_args=(
    --root .
    --object-directory .pio/build/native-coverage
    --filter 'src/'
    --exclude 'src/dronecan/'
    --exclude 'src/punder_can/esp32/'
    --print-summary
    --html-details coverage/index.html
    --xml coverage/coverage.xml
)
if [[ -n "$fail_under" ]]; then
    gcovr_args+=(--fail-under-line "$fail_under")
fi

gcovr "${gcovr_args[@]}"
echo "HTML report: coverage/index.html"
