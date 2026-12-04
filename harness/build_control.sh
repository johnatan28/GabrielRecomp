#!/usr/bin/env bash
# Builds an OLD commit of GabrielRecomp in an isolated directory, to produce a failing *control* run for a bug
# (a bug is only "verified" if the same scenario fails on the exe without the fix).
#
#   bash harness/build_control.sh <commit> [<toolkit-patch-commit>]
#
# Everything lands in logs/harness/control-<commit>/ (git-ignored). Nothing in the working tree, index, stash or
# the real toolkit checkout is touched: the source comes from `git archive`, the toolkit from a local clone of the
# pinned commit with that commit's own local patch applied, and the generated sources are COPIED (never committed).
# Output: logs/harness/control-<commit>/build/Release/GabrielRecomp.exe
set -euo pipefail

COMMIT="${1:?usage: build_control.sh <commit>}"
REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -W)"  # native C:/ path: git/cmake are not MSYS programs
SHORT="$(git -C "$REPO" rev-parse --short "$COMMIT")"
DEST="$REPO/logs/harness/control-$SHORT"
CMAKE="${CMAKE:-C:/Program Files (x86)/Microsoft Visual Studio/2022/BuildTools/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe}"
PIN="$(grep -oE 'checkout [0-9a-f]{40}' "$REPO/tools/patches/README.md" | head -1 | awk '{print $2}')"

[ -n "$PIN" ] || { echo "cannot read the toolkit pin from tools/patches/README.md"; exit 2; }
[ -d "$DEST" ] && { echo "$DEST already exists; delete it first (it is only a build cache)"; exit 2; }
mkdir -p "$DEST/src-tree"

echo "== source at $SHORT"
git -C "$REPO" archive "$COMMIT" | tar -x -C "$DEST/src-tree"

echo "== toolkit $PIN + the local patch as of $SHORT"
git clone -q --no-hardlinks "$REPO/tools/xboxrecomp" "$DEST/src-tree/tools/xboxrecomp"
git -C "$DEST/src-tree/tools/xboxrecomp" checkout -q "$PIN"
git -C "$DEST/src-tree/tools/xboxrecomp" status --short | head -3   # must be empty
git -C "$REPO" show "$COMMIT:tools/patches/xboxrecomp-local.patch" > "$DEST/local.patch"
git -C "$DEST/src-tree/tools/xboxrecomp" apply "$DEST/local.patch"

echo "== generated sources (copied; game-derived, stay git-ignored)"
mkdir -p "$DEST/src-tree/src/recomp"
cp -r "$REPO/src/recomp/gen" "$DEST/src-tree/src/recomp/gen"
[ -f "$REPO/game/default_analysis.json" ] && echo "(analysis json lives in game/, found by the exe at run time)"

echo "== configure + build (Release, ~8 min)"
"$CMAKE" -S "$DEST/src-tree" -B "$DEST/build" -G "Visual Studio 17 2022" -A x64 > "$DEST/configure.log" 2>&1
"$CMAKE" --build "$DEST/build" --config Release --parallel > "$DEST/build.log" 2>&1
ls -la "$DEST/build/Release/GabrielRecomp.exe"
echo "BUILD_OK $DEST/build/Release/GabrielRecomp.exe"
