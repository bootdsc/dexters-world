#!/usr/bin/env bash
# Every check the project has, in one run, with each verdict line printed at the end.
#   bash tools/verify-all.sh
# Host tests, render tests (scenes dumped to dev/shots/final), both firmware builds with their
# RAM sections, and the browser build with its headless test (screenshots in dev/shots/).
set -u
cd "$(dirname "$0")/.."
mkdir -p dev/logs dev/shots/final
Q=D:/GLM/.claude/bin/q.py
SZ=D:/GLM/.pio-core/packages/toolchain-xtensa-esp-elf/bin/xtensa-esp32s3-elf-size.exe
NODE=D:/GLM/.tools/node22/node.exe

cmd //c "tools\\pio.cmd test -e native" > dev/logs/final_native.txt 2>&1
DW_DUMP="$(cd dev/shots/final && pwd -W)" cmd //c "tools\\pio.cmd test -e native-render" > dev/logs/final_render.txt 2>&1
cmd //c "tools\\pio.cmd run -e dexter -j 6" > dev/logs/final_dexter.txt 2>&1
cmd //c "tools\\pio.cmd run -e dexter-dev -j 6" > dev/logs/final_dexter_dev.txt 2>&1
python -B web/build.py > dev/logs/final_webbuild.txt 2>&1
$NODE web/test_web.mjs > dev/logs/final_web.txt 2>&1

echo "native:        $(grep -E 'test cases:' dev/logs/final_native.txt | tail -1)"
echo "native-render: $(grep -E 'test cases:' dev/logs/final_render.txt | tail -1)"
echo "dexter:        $(grep -E 'SUCCESS|FAILED' dev/logs/final_dexter.txt | tail -1) $(grep -E '^RAM:' dev/logs/final_dexter.txt | tail -1)"
echo "dexter-dev:    $(grep -E 'SUCCESS|FAILED' dev/logs/final_dexter_dev.txt | tail -1) $(grep -E '^RAM:' dev/logs/final_dexter_dev.txt | tail -1)"
echo "warnings (src): $(grep -E 'src[\\/].*warning' dev/logs/final_dexter.txt dev/logs/final_dexter_dev.txt | wc -l)"
echo "web build:     $(grep -E 'BUILD' dev/logs/final_webbuild.txt | tail -1)"
echo "web test:      $(tail -1 dev/logs/final_web.txt)"
if [ -f .pio/build/dexter/firmware.elf ]; then
  $SZ -A .pio/build/dexter/firmware.elf | grep -E '^\.dram0\.(data|bss)|^\.dram0\.heap_start'
fi
