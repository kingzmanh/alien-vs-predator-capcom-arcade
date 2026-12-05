#!/bin/bash
# regenerate + build + run hidden until no unknown code address is hit
# usage: tools/iterate.sh <frames> [extra avsp args]
cd "$(dirname "$0")/.."
F=${1:-600}; shift
touch seeds.txt
for i in $(seq 1 40); do
  rm -f misses.txt
  ./avsp.exe --headless $F "$@" > out/run.log 2>&1; rc=$?
  if [ -s misses.txt ]; then
    cat misses.txt >> seeds.txt; echo "iter $i: miss $(cat misses.txt | tr '\n' ' ')"
    python tools/recomp68k.py roms/prog_code.bin roms/prog_data.bin src/gen --seeds seeds.txt | tail -1
    mingw32-make -j16 2>&1 | grep -E "error|Error" | head
  else
    echo "iter $i: rc=$rc $(tail -1 out/run.log)"; break
  fi
done
