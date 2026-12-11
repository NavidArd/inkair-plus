#!/bin/sh
# Builds the simulator and runs every scenario. Logs and screen frames go to <output>/<scenario>/.
#   tools/sim/run_all.sh [output folder]
cd "$(dirname "$0")"
OUT="${1:-/tmp/inkair_sim_out}"
./build.sh /tmp/inkair_sim || exit 1
fail=0
for s in scenarios/*.txt; do
  n=$(basename "$s" .txt)
  rm -rf "$OUT/$n"; mkdir -p "$OUT/$n"
  if /tmp/inkair_sim "$s" "$OUT/$n" > "$OUT/$n/log.txt"; then r=ok; else r=FAILED; fail=1; fi
  echo "== $n: $r"
  sed -n '/^SUMMARY/,$p' "$OUT/$n/log.txt" | sed 1d
done
exit $fail
