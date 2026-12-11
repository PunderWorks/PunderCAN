#!/usr/bin/env bash
# size_m0.sh — how much flash and RAM the node core costs on a Cortex-M0+
# (the STM32C092 bridge). Builds examples/size_m0 (a SmallNode) with the
# core, libcanard and the generated code, -Os and --gc-sections, and an empty
# program with the same libc, and prints both. Reports only: it fails only if
# the build does.
#
# Usage: scripts/size_m0.sh [toolchain bin dir]
#   default: arm-none-eabi-* on PATH (apt install gcc-arm-none-eabi), else
#   PlatformIO's toolchain-gccarmnoneeabi package.
set -euo pipefail

cd "$(dirname "$0")/.."
root=$(pwd)

bin="${1:-}"
if [[ -z "$bin" ]]; then
    if command -v arm-none-eabi-g++ >/dev/null 2>&1; then
        bin=$(dirname "$(command -v arm-none-eabi-g++)")
    else
        bin=~/.platformio/packages/toolchain-gccarmnoneeabi/bin
    fi
fi

out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT

cpu=(-mcpu=cortex-m0plus -mthumb)
flags=("${cpu[@]}" -Os -ffunction-sections -fdata-sections -I"$root/src" -I"$root/src/dronecan")
cxx=("${flags[@]}" -std=c++14 -fno-exceptions -fno-rtti -fno-threadsafe-statics)
link=("${cpu[@]}" -Wl,--gc-sections --specs=nano.specs --specs=nosys.specs)

for f in src/punder_can/*.cpp examples/size_m0/main.cpp; do
    "$bin/arm-none-eabi-g++" "${cxx[@]}" -c "$f" -o "$out/$(basename "$f").o"
done
for f in src/dronecan/*.c; do
    "$bin/arm-none-eabi-gcc" "${flags[@]}" -c "$f" -o "$out/$(basename "$f").o"
done
# nosys.specs warns that its stubs (_read, _write, ...) always fail; harmless here.
"$bin/arm-none-eabi-g++" "${link[@]}" "$out"/*.o -o "$out/node.elf" 2>/dev/null

echo 'extern "C" void _exit(int){for(;;){}} int main(){for(;;){}}' > "$out/empty.cpp"
"$bin/arm-none-eabi-g++" "${cpu[@]}" -Os "${link[@]}" "$out/empty.cpp" -o "$out/empty.elf" 2>/dev/null

echo "SmallNode on Cortex-M0+ (-Os):"
"$bin/arm-none-eabi-size" "$out/node.elf"
echo
echo "Empty program, same libc (subtract this):"
"$bin/arm-none-eabi-size" "$out/empty.elf"
echo
echo "Largest symbols:"
"$bin/arm-none-eabi-nm" --size-sort -S -C "$out/node.elf" | tail -12
