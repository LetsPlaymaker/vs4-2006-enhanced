#!/bin/bash
# make_profile.sh PACKAGE STATE_NIGHT SETTINGS_NIGHT STATE_DAY [OUT]
#
# The game's profile for profile-guided optimization (installer: sdk/games/vs4/
# pgo.profdata, used when the game is built on the player's PC). Run again
# whenever the recompiled code or the hand-written game sources change: a
# function changed since is compiled as without a profile.
#
# PACKAGE: an installed package folder with its game built (toolchain, ISO).
# It is copied to PACKAGE-pgo (hard links for toolchain/ISO), built there with
# instrumentation (plus pgo_dump.cpp, which writes the profile while the game
# runs: it ends without exit handlers) and played headless three times: the
# night match from STATE_NIGHT with SETTINGS_NIGHT (3x), the day match from
# STATE_DAY (2x), and the attract mode from power-on. The merged profile goes
# to OUT (default: games/vs4/pgo.profdata beside this script's engine).
set -eu
here=$(cd "$(dirname "$0")" && pwd)
pkg=$(cd "$1" && pwd); night=$2; night_settings=$3; day=$4
out=${5:-$here/../../games/vs4/pgo.profdata}
I=$pkg-pgo; P=$I/pgo-runs
rm -rf "$I"; mkdir -p "$I"
for e in "$pkg"/*; do
  b=$(basename "$e")
  case $b in toolchain|ISO) cp -rl "$e" "$I/" ;; build|user) ;; *) cp -r "$e" "$I/" ;; esac
done
cp "$here/pgo_dump.cpp" "$I/sdk/games/common/"
T=$I/sdk/package.toml
sed -i -e 's|^cxx_flags = \["-std=c++20", "-O2",|cxx_flags = ["-std=c++20", "-O2", "-fprofile-instr-generate", "-mllvm", "-disable-vp=true",|' \
       -e 's|^link_flags = \[|link_flags = ["-fprofile-instr-generate", |' \
       -e 's|^common_sources = \[|common_sources = ["pgo_dump.cpp", |' "$T"
rm -f "$I/sdk/games/vs4/pgo.profdata"
EXE=$(ls "$I"/*.exe | head -1)
VS4E_NO_PGO=1 "$EXE" --build --force > "$I/pgo-build.log" 2>&1
mkdir -p "$P"
w() { cygpath -w "$1" 2>/dev/null || echo "$1"; }
run() {  # NAME SECONDS SETTINGS ARGS...
  local name=$1 secs=$2 settings=$3; shift 3
  local D=$P/data_$name; rm -rf "$D"; mkdir -p "$D"
  [ -n "$settings" ] && cp "$settings" "$D/settings_vs4.toml"
  PGO_FILE="$(w "$P")/$name.profraw" PGO_SECONDS=$((secs - 10)) \
    "$EXE" --play --headless --no-audio --timeout $((secs + 60)) --data-dir "$(w "$D")" "$@" > "$D/out.txt" 2>&1 || true
}
run night 165 "$night_settings" --load-state "$(w "$night")" --benchmark 160 --resolution 3
run day 80 "" --load-state "$(w "$day")" --benchmark 75 --resolution 2
run attract 160 ""
PD=$(ls "$I"/toolchain/*/bin/llvm-profdata.exe "$I"/toolchain/*/bin/llvm-profdata 2>/dev/null | head -1)
"$PD" merge -o "$out" "$P"/*.profraw
echo "profile: $out ($(wc -c < "$out") bytes)"
