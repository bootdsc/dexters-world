#!/bin/sh
# Every check, one after another, each ending in its own verdict line: the
# host tests, the two board compiles (nothing is flashed), the web build and
# the browser suites. Run from the repo root: sh tools/run_all.sh
NODE="${NODE:-node}"   # set NODE to a node 22 or later if it is not on the path
echo "== native";        cmd //c "tools\pio.cmd test -e native" 2>&1 | grep -E "test cases:|FAIL" | tail -5
echo "== native-render"; cmd //c "tools\pio.cmd test -e native-render" 2>&1 | grep -E "test cases:|FAIL" | tail -5
echo "== dexter";        cmd //c "tools\pio.cmd run -e dexter -j 6" 2>&1 | grep -E "SUCCESS|FAILED|error:" | tail -3
echo "== dexter-dev";    cmd //c "tools\pio.cmd run -e dexter-dev -j 6" 2>&1 | grep -E "SUCCESS|FAILED|error:" | tail -3
echo "== web build";     python -B web/build.py 2>&1 | grep -E "error|BUILD"
for t in tools/press_map.mjs tools/press_fight.mjs tools/press_ride.mjs web/test_web.mjs web/test_save.mjs tools/live/test_live.mjs tools/press_pause_settings.mjs tools/press_run_toggle.mjs web/test_sound.mjs; do
  echo "== $t"
  "$NODE" "$t" 2>&1 | grep -E "^FAIL|VERDICT"
done
