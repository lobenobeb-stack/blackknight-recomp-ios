#!/bin/sh
# Private Mac build (milestone 31): link Gabe's generated code +
# adapter into the unsigned iOS IPA on a Mac HE controls.
# GPL-2.0-only. NEVER run this in public CI / Codemagic / GitHub
# Actions: the generated dir is private disc-derived code and must
# not be uploaded. Public CI builds the placeholder IPA only.
#
# Usage (on the Mac, generated dir + private dir already copied
# there by Gabe himself, e.g. external drive / local network):
#   tools/private_build_mac.sh <generated-dir> <private-dir> [out-dir]
# generated-dir: ppc_recomp.*.cpp, ppc_recomp.h, ppc_regions.cpp,
#   rene8p/ppc_func_mapping.cpp, generated_adapter.cpp
# private-dir:   GameData/main.dol, Artwork/background.jpg,
#   manifest.json (placeholder:false, function_count=28819)
# Output: <out-dir>/SonicAndTheBlackKnight.ipa (injected, verified)
#         + <out-dir>/verify.json diagnostics (counts only)
# Then SideStore-install that IPA. See docs/SIDESTORE_BOOT.md.
set -eu
GEN=${1:?usage: private_build_mac.sh <generated-dir> <private-dir> [out-dir]}
PRIV=${2:?usage: private_build_mac.sh <generated-dir> <private-dir> [out-dir]}
OUT=${3:-"$PWD/private-out"}
ROOT=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
case "$GEN" in /*) ;; *) GEN="$PWD/$GEN" ;; esac
case "$PRIV" in /*) ;; *) PRIV="$PWD/$PRIV" ;; esac
mkdir -p "$OUT"
fail() { echo "ERROR: $*" >&2; exit 1; }
[ "$(uname)" = "Darwin" ] || fail "private iOS build needs macOS/Xcode (got $(uname)); generated code must not go to public CI instead"
command -v xcodebuild >/dev/null || fail "xcodebuild not found (install Xcode)"
command -v xcodegen >/dev/null || fail "xcodegen not found (brew install xcodegen)"
command -v python3 >/dev/null || fail "python3 not found"
for f in ppc_recomp.h ppc_regions.cpp generated_adapter.cpp \
         rene8p/ppc_func_mapping.cpp; do
  [ -f "$GEN/$f" ] || fail "generated dir missing $f (rerun build_generated.py + generate_adapter.py on Windows)"
done
[ -f "$PRIV/GameData/main.dol" ] || fail "private dir missing GameData/main.dol"
[ -f "$PRIV/manifest.json" ] || fail "private dir missing manifest.json"
grep -q '"placeholder": *false' "$PRIV/manifest.json" \
  || fail "manifest placeholder is not false"
# Refuse to build inside a git worktree that could commit the
# generated dir by accident: generated dir must be gitignored or
# outside the repo.
case "$GEN" in
  "$ROOT"/*)
    git -C "$ROOT" check-ignore -q "$GEN" \
      || fail "generated dir inside repo but not gitignored: $GEN" ;;
esac
cd "$ROOT"
python3 tools/prepare_private_build.py --generated-dir "$GEN" \
  --manifest "$PRIV/manifest.json" --force
cd ios
xcodegen generate --spec project.private.yml
cd "$ROOT"
# Host-side hook/shim compile check first (fast fail, no signing).
cmake -S . -B "$OUT/build-host" -DCMAKE_BUILD_TYPE=Release \
  -DBKR_GENERATED_DIR="$GEN" >/dev/null
cmake --build "$OUT/build-host" -j 4 >/dev/null
ctest --test-dir "$OUT/build-host" --output-on-failure
xcodebuild -project ios/BlackKnightRecompIOS.xcodeproj \
  -scheme BlackKnightRecompIOS -configuration Release \
  -sdk iphoneos -destination 'generic/platform=iOS' \
  -derivedDataPath "$OUT/DerivedData" \
  CODE_SIGNING_ALLOWED=NO build
APP=$(find "$OUT/DerivedData/Build/Products" -name '*.app' -maxdepth 3 | head -n 1)
[ -n "$APP" ] || fail "no .app produced"
# Executable must be arm64 Mach-O before packaging.
EXE="$APP/$(basename "$APP" .app)"
file "$EXE" | grep -q 'arm64' || fail "executable is not arm64: $(file "$EXE")"
rm -rf "$OUT/Payload"
mkdir -p "$OUT/Payload"
cp -R "$APP" "$OUT/Payload/"
CLEAN="$OUT/BlackKnightRecompIOS-private-clean.ipa"
rm -f "$CLEAN"
(cd "$OUT" && zip -qry "$CLEAN" Payload)
python3 tools/inject_private.py --ipa "$CLEAN" --private-dir "$PRIV" \
  --out "$OUT/SonicAndTheBlackKnight.ipa"
python3 tools/verify_injection.py \
  --ipa "$OUT/SonicAndTheBlackKnight.ipa" \
  --manifest "$PRIV/manifest.json" --expect-functions 28819 \
  --json > "$OUT/verify.json"
python3 tools/verify_injection.py \
  --ipa "$OUT/SonicAndTheBlackKnight.ipa" \
  --manifest "$PRIV/manifest.json" --expect-functions 28819
echo "OK private IPA: $OUT/SonicAndTheBlackKnight.ipa"
echo "Next: SideStore install, then docs/SIDESTORE_BOOT.md checklist."
echo "Do not upload this IPA or the generated dir anywhere."
