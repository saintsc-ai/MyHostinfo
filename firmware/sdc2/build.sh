#!/bin/bash
# 빌드 → dist/SDC2_hostinfo_v<판>.bin (순정 업데이트 화면은 이름이 SDC2 로 시작해야 받는다)
# 서버 기본 목록을 넣으려면: HOSTINFO_SERVERS="192.168.0.10,192.168.0.11" ./build.sh
set -euo pipefail
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
args=()
[ -n "${HOSTINFO_SERVERS:-}" ] && args+=(-DHOSTINFO_SERVERS="$HOSTINFO_SERVERS")
idf.py ${args[@]+"${args[@]}"} build
ver=$(sed -n 's/^CONFIG_APP_PROJECT_VER="\(.*\)"/\1/p' sdkconfig.defaults)
bin=build/hostinfo-sdc2.bin
size=$(stat -f %z "$bin" 2>/dev/null || stat -c %s "$bin")
cap=778240   # 순정 업데이트가 받는 크기(sdc2-desk-clock DEVICE-FACTS)
[ "$size" -le "$cap" ] || { echo "too big: $size > $cap"; exit 1; }
info=$(esptool.py image_info --version 2 "$bin")
for want in "Chip ID: 12 (ESP32-C2)" "Flash size: 4MB" "Flash freq: 60m" "Flash mode: DIO"; do   # 순정과 같은 머리(DEVICE-FACTS)
  grep -qF "$want" <<<"$info" || { echo "image header: missing '$want'"; exit 1; }
done
mkdir -p dist
cp "$bin" "dist/SDC2_hostinfo_v$ver.bin"
echo "OK dist/SDC2_hostinfo_v$ver.bin ($size bytes, cap $cap)"
