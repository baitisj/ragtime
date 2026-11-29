#!/bin/bash -e
#
# Cross-builds sotto for 64-bit Windows at the commit pinned in
# packaging/sotto.sh and puts in OUT_DIR (default build-win/build-sotto/out):
#   sotto.dll (it needs only Windows' own DLLs)
#   licences/sotto.txt (MIT), licences/kissfft.txt (kiss_fft, BSD-3, built in)
#   commit.txt (the sotto commit built)
# make-zip.sh runs it and puts them beside ragtime.exe, which loads
# sotto.dll at run time.
#
# Needs the posix-thread MinGW-w64 GCC (gcc-mingw-w64-x86-64-posix), make
# and git. Set SOTTO_SOURCE to a checkout to build that instead of
# cloning; its c/ folder's objects are rebuilt.

cd "$(dirname "$(realpath "$0")")/../.."
ROOT=$PWD
. packaging/sotto.sh
WORK=${SOTTO_WORK:-$ROOT/build-win/build-sotto}
OUT=${1:-$WORK/out}
SRC=${SOTTO_SOURCE:-$WORK/sotto}
HOST=x86_64-w64-mingw32
CC_WIN=$HOST-gcc-posix

if [ -z "$SOTTO_SOURCE" ]; then
    if [ ! -d "$SRC/.git" ]; then
        git clone --quiet "$SOTTO_REPO" "$SRC"
    fi
    git -C "$SRC" fetch --quiet origin "$SOTTO_COMMIT" 2>/dev/null || git -C "$SRC" fetch --quiet origin
    git -C "$SRC" -c advice.detachedHead=false checkout --quiet "$SOTTO_COMMIT"
fi

# sotto's objects as its Makefile compiles them (the variant's flags with
# them), then one DLL from them. sotto.h marks the API dllexport when
# SOTTO_BUILD is defined, which sotto's sources do, so only the API is
# exported. The GCC runtime goes inside it, so it needs no
# libgcc_s_seh-1.dll.
make -C "$SRC/c" --no-print-directory clean VARIANT="$SOTTO_VARIANT" > /dev/null
make -C "$SRC/c" --no-print-directory libsotto.a VARIANT="$SOTTO_VARIANT" \
    CC="$CC_WIN" AR="$HOST-ar" > /dev/null
mkdir -p "$OUT/licences"
"$CC_WIN" -shared -static-libgcc -o "$OUT/sotto.dll" \
    -Wl,--whole-archive "$SRC/c/libsotto.a" -Wl,--no-whole-archive -lm
# Leave the checkout's c/ folder clean for a native build after this one.
make -C "$SRC/c" --no-print-directory clean VARIANT="$SOTTO_VARIANT" > /dev/null
rm -f "$OUT/libcodec2.dll" "$OUT/licences/codec2.txt"   # an earlier pin's
"$HOST-strip" "$OUT/sotto.dll"

# It may not need a MinGW DLL that isn't in the zip.
extra=$("$HOST-objdump" -p "$OUT/sotto.dll" | awk '/DLL Name:/ {print $3}' \
    | grep -v -i -x -e KERNEL32.dll -e msvcrt.dll || true)
if [ -n "$extra" ]; then
    echo "sotto.dll needs DLLs the zip doesn't carry: $extra" >&2
    exit 1
fi

cp "$SRC/LICENSE" "$OUT/licences/sotto.txt"
cp "$SRC/c/kissfft/COPYING" "$OUT/licences/kissfft.txt"
git -C "$SRC" rev-parse HEAD > "$OUT/commit.txt"
echo "sotto.dll ($(git -C "$SRC" rev-parse --short HEAD)) in $OUT"
