#!/bin/sh
# Builds the portable core (networking, auth, Spotify API, LRCLIB) for the host
# and runs the unit tests. Pass --live to also hit LRCLIB / Spotify endpoints.
set -e
cd "$(dirname "$0")/.."
OUT=build-host
mkdir -p "$OUT"
rm -f "$OUT"/*.o
gcc -O1 -c -DQUIRC_FLOAT_TYPE=float -DQUIRC_MAX_REGIONS=65534 -Isource/third_party/quirc source/third_party/quirc/*.c source/third_party/qrcodegen/qrcodegen.c
mv -f ./*.o "$OUT/"
g++ -std=gnu++17 -O1 -g -Wall -Wextra -Wno-unused-parameter -DQUIRC_MAX_REGIONS=65534 -Iinclude -Isource/third_party/quirc -Isource/third_party/qrcodegen \
  source/core/util.cpp source/core/paths.cpp source/core/crypto.cpp \
  source/networking/http.cpp source/networking/network.cpp \
  source/spotify/types.cpp source/spotify/auth.cpp source/spotify/api.cpp \
  source/spotify/playback.cpp source/spotify/devices.cpp source/spotify/search.cpp \
  source/spotify/library.cpp source/spotify/phonelogin.cpp source/lyrics/lrclib.cpp source/auth/qrdecode.cpp source/auth/lanreceiver.cpp tests/host_tests.cpp \
  "$OUT"/*.o \
  -ljson-c -lcurl -lmbedcrypto -lpthread -lm -o "$OUT/host_tests"
export S3DS_DATA="$OUT/data"
rm -rf "$S3DS_DATA"
[ -z "$S3DS_CA" ] && [ -f /root/.ccr/ca-bundle.crt ] && export S3DS_CA=/root/.ccr/ca-bundle.crt
"$OUT/host_tests" "$@"
