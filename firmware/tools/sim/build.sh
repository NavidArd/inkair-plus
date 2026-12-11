#!/bin/sh
# Builds the firmware against the fake CoreInk:  tools/sim/build.sh [output file]
set -e
cd "$(dirname "$0")/../.."
S=inkair_plus
g++ -DINKAIR_SIM -std=c++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -I tools/sim/inc -I "$S" "$S/main.cpp" "$S/ui.cpp" "$S/fonts.cpp" tools/sim/sim.cpp -o "${1:-/tmp/inkair_sim}"
