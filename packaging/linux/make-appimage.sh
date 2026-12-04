#!/bin/bash -e
#
# Builds dist/Ragtime-<version>-beta-<hash>-x86_64.AppImage.
#
# By default it configures and builds a Release tree in build-appimage. Set
# BUILD_DIR to package a tree you have already built (it must hold
# app/ragtime). The first run downloads linuxdeploy and its GTK plugin into
# packaging/linux/tools.
#
# The AppImage carries the libraries of the system it was built on, so build
# it on the oldest Linux it should run on (Ubuntu 24.04: glibc 2.39).
#
# Hamlib is built from source and linked in (-DRAGTIME_BUILD_HAMLIB=ON,
# needing autoconf, automake and libtool), as on Windows and the Mac, so
# every download has the same Hamlib, whatever the build system's is.
#
# It carries libsotto, for voice messages, built by packaging/build-sotto.sh
# at the pinned commit (or set RAGTIME_SOTTO_DIR to its output), with its
# licences (sotto's and kiss_fft's) in usr/share/doc/ragtime/licences.

cd "$(dirname "$(realpath "$0")")/../.."
ROOT=$PWD
. packaging/release-name.sh
ARCH=$(uname -m)
OUT="$ROOT/dist/Ragtime-$RAGTIME_RELEASE-$ARCH.AppImage"

if [ -z "$BUILD_DIR" ]; then
    BUILD_DIR="$ROOT/build-appimage"
    cmake -S . -B "$BUILD_DIR" -DCMAKE_BUILD_TYPE=Release -DRAGTIME_TESTS=OFF -DRAGTIME_BUILD_SOTTO=OFF \
        -DRAGTIME_BUILD_HAMLIB=ON
    cmake --build "$BUILD_DIR" -j"$(nproc)"
fi

SOTTO_DIR=${RAGTIME_SOTTO_DIR:-$ROOT/build-sotto/out}
if [ -z "$RAGTIME_SOTTO_DIR" ]; then
    packaging/build-sotto.sh "$SOTTO_DIR"
fi

TOOLS="$ROOT/packaging/linux/tools"
mkdir -p "$TOOLS"
if [ ! -x "$TOOLS/linuxdeploy-$ARCH.AppImage" ]; then
    curl -fL -o "$TOOLS/linuxdeploy-$ARCH.AppImage" \
        "https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-$ARCH.AppImage"
    chmod +x "$TOOLS/linuxdeploy-$ARCH.AppImage"
fi
if [ ! -x "$TOOLS/linuxdeploy-plugin-gtk.sh" ]; then
    curl -fL -o "$TOOLS/linuxdeploy-plugin-gtk.sh" \
        "https://raw.githubusercontent.com/linuxdeploy/linuxdeploy-plugin-gtk/master/linuxdeploy-plugin-gtk.sh"
    chmod +x "$TOOLS/linuxdeploy-plugin-gtk.sh"
fi
export PATH="$TOOLS:$PATH"
# No FUSE in containers and CI: let the tools unpack themselves instead.
export APPIMAGE_EXTRACT_AND_RUN=1

WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT
# The icon's file name must match Icon= in the desktop file.
cp app/res/ragtime.png "$WORK/ragtime.png"

cd "$WORK"
# libheif finds its HEVC decoder (libde265) as a plugin, which linuxdeploy
# doesn't follow: it goes in the AppDir by hand, with libde265 deployed
# beside the other libraries, and Ragtime loads libde265 and points libheif
# at the plugin (image/src/Codec.cpp).
PLUGIN_ARGS=()
PLUGIN_DIR=$(pkg-config --variable=libdir libheif 2>/dev/null)/libheif/plugins
if [ -f "$PLUGIN_DIR/libheif-libde265.so" ]; then
    mkdir -p AppDir/usr/lib/libheif/plugins
    cp "$PLUGIN_DIR/libheif-libde265.so" AppDir/usr/lib/libheif/plugins/
    DE265=$(ldd "$PLUGIN_DIR/libheif-libde265.so" | awk '/libde265\.so/ {print $3}')
    if [ -n "$DE265" ]; then PLUGIN_ARGS=(--library "$DE265"); fi
fi
# libsotto is loaded at run time, so linuxdeploy is told of it (it needs
# only libm). Ragtime looks for it in usr/lib (voice/Sotto.cpp).
PLUGIN_ARGS+=(--library "$SOTTO_DIR/libsotto.so.0")
mkdir -p AppDir/usr/share/doc/ragtime/licences
cp "$SOTTO_DIR"/licences/*.txt AppDir/usr/share/doc/ragtime/licences/
# The translations (po/) in usr/share/locale, where Ragtime looks from
# usr/bin, with the system wxWidgets' own catalogs for those languages
# (wx3.2-i18n) when they are installed.
if [ -d "$BUILD_DIR/app/locale" ]; then
    for dir in "$BUILD_DIR"/app/locale/*/; do
        lang=$(basename "$dir")
        mkdir -p "AppDir/usr/share/locale/$lang/LC_MESSAGES"
        cp "$dir"LC_MESSAGES/*.mo "AppDir/usr/share/locale/$lang/LC_MESSAGES/"
        for wxmo in /usr/share/locale/"$lang"/LC_MESSAGES/wxstd*.mo; do
            if [ -f "$wxmo" ]; then cp "$wxmo" "AppDir/usr/share/locale/$lang/LC_MESSAGES/"; fi
        done
    done
fi
# Hamlib is built into ragtime (LGPL-2.1).
if [ -f "$BUILD_DIR/_deps/hamlib/src/hamlib_build/COPYING.LIB" ]; then
    cp "$BUILD_DIR/_deps/hamlib/src/hamlib_build/COPYING.LIB" AppDir/usr/share/doc/ragtime/licences/hamlib.txt
fi
# RNNoise is built into ragtime (BSD-3-Clause).
if [ -f "$BUILD_DIR/_deps/rnnoise-src/COPYING" ]; then
    cp "$BUILD_DIR/_deps/rnnoise-src/COPYING" AppDir/usr/share/doc/ragtime/licences/rnnoise.txt
fi
export LDAI_OUTPUT="Ragtime.AppImage"
"linuxdeploy-$ARCH.AppImage" \
    --appdir AppDir \
    --executable "$BUILD_DIR/app/ragtime" \
    "${PLUGIN_ARGS[@]}" \
    --desktop-file "$ROOT/packaging/linux/ragtime.desktop" \
    --icon-file ragtime.png \
    --plugin gtk \
    --output appimage

mkdir -p "$ROOT/dist"
mv Ragtime.AppImage "$OUT"
"$OUT" --version
echo "Done: $OUT"
