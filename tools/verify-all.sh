#!/usr/bin/env bash
# Every check the project has, in one run, with each verdict line printed at the end.
#   bash tools/verify-all.sh
# Host tests, render tests (scenes dumped to dev/shots/final), both firmware builds with their
# RAM sections, and the browser build with its headless tests (screenshots in dev/shots/).
# node and the PlatformIO core come from local.env (see local.env.example), else the PATH.
set -u
cd "$(dirname "$0")/.."
mkdir -p dev/logs dev/shots/final
# A setting: the environment first, then local.env, with forward slashes.
setting() {
  local v="${!1:-}"
  if [ -z "$v" ] && [ -f local.env ]; then v="$(sed -n "s/^$1=//p" local.env | tr -d '\r' | tail -1)"; fi
  printf '%s' "${v//\\//}"
}
NODE="$(setting DW_NODE)"; NODE="${NODE:-node}"
SZ="$(setting DW_PIO_CORE)/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-size.exe"
[ -x "$SZ" ] || SZ="$(command -v xtensa-esp32s3-elf-size || true)"

cmd //c "tools\\pio.cmd test -e native" > dev/logs/final_native.txt 2>&1
DW_DUMP="$(cd dev/shots/final && pwd -W)" cmd //c "tools\\pio.cmd test -e native-render" > dev/logs/final_render.txt 2>&1
cmd //c "tools\\pio.cmd run -e dexter -j 6" > dev/logs/final_dexter.txt 2>&1
cmd //c "tools\\pio.cmd run -e dexter-dev -j 6" > dev/logs/final_dexter_dev.txt 2>&1
python -B web/build.py > dev/logs/final_webbuild.txt 2>&1
"$NODE" web/test_web.mjs > dev/logs/final_web.txt 2>&1
"$NODE" web/test_save.mjs > dev/logs/final_save.txt 2>&1
"$NODE" web/test_sound.mjs > dev/logs/final_sound.txt 2>&1

echo "native:        $(grep -E 'test cases:' dev/logs/final_native.txt | tail -1)"
echo "native-render: $(grep -E 'test cases:' dev/logs/final_render.txt | tail -1)"
echo "dexter:        $(grep -E 'SUCCESS|FAILED' dev/logs/final_dexter.txt | tail -1) $(grep -E '^RAM:' dev/logs/final_dexter.txt | tail -1)"
echo "dexter-dev:    $(grep -E 'SUCCESS|FAILED' dev/logs/final_dexter_dev.txt | tail -1) $(grep -E '^RAM:' dev/logs/final_dexter_dev.txt | tail -1)"
echo "warnings (src): $(grep -E 'src[\\/].*warning' dev/logs/final_dexter.txt dev/logs/final_dexter_dev.txt | wc -l)"
echo "web build:     $(grep -E 'BUILD' dev/logs/final_webbuild.txt | tail -1)"
echo "web test:      $(tail -1 dev/logs/final_web.txt)"
echo "save test:     $(tail -1 dev/logs/final_save.txt)"
echo "sound test:    $(tail -1 dev/logs/final_sound.txt)"
if [ -n "$SZ" ] && [ -f .pio/build/dexter/firmware.elf ]; then
  "$SZ" -A .pio/build/dexter/firmware.elf | grep -E '^\.dram0\.(data|bss)|^\.dram0\.heap_start'
fi
