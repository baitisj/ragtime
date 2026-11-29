#!/bin/bash -e
#
# Builds libsotto at the commit pinned in sotto.sh and puts in OUT_DIR
# (default build-sotto/out):
#   libsotto.so.0 (it needs only libm)
#   licences/sotto.txt (MIT), licences/kissfft.txt (kiss_fft, BSD-3, built in)
# Needs make, a C compiler and git. Set SOTTO_SOURCE to a checkout to build
# that instead of cloning.

cd "$(dirname "$(realpath "$0")")/.."
ROOT=$PWD
. packaging/sotto.sh
WORK=${SOTTO_WORK:-$ROOT/build-sotto}
OUT=${1:-$WORK/out}
SRC=${SOTTO_SOURCE:-$WORK/sotto}

if [ -z "$SOTTO_SOURCE" ]; then
    if [ ! -d "$SRC/.git" ]; then
        git clone --quiet "$SOTTO_REPO" "$SRC"
    fi
    git -C "$SRC" fetch --quiet origin "$SOTTO_COMMIT" 2>/dev/null || git -C "$SRC" fetch --quiet origin
    git -C "$SRC" -c advice.detachedHead=false checkout --quiet "$SOTTO_COMMIT"
fi

make -C "$SRC/c" --no-print-directory clean VARIANT="$SOTTO_VARIANT" > /dev/null
make -C "$SRC/c" --no-print-directory libsotto.so VARIANT="$SOTTO_VARIANT" > /dev/null

mkdir -p "$OUT/licences"
cp -L "$SRC/c/libsotto.so.0" "$OUT/libsotto.so.0"
rm -f "$OUT"/libcodec2.so* "$OUT/licences/codec2.txt"   # an earlier pin's
cp "$SRC/LICENSE" "$OUT/licences/sotto.txt"
cp "$SRC/c/kissfft/COPYING" "$OUT/licences/kissfft.txt"
echo "libsotto ($(git -C "$SRC" rev-parse --short HEAD)) in $OUT"
