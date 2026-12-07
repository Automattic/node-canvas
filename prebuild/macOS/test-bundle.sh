#!/bin/bash
set -Eeuo pipefail

script_dir=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
cleanup() {
  rm -f "$tmp/common.c" "$tmp/decoder.c" "$tmp/main.c" \
    "$tmp/libnc_fixture_common.dylib" "$tmp/libnc_fixture_decoder.dylib" \
    "$tmp/build/Release/canvas.node" \
    "$tmp/build/Release/libnc_fixture_common.dylib" \
    "$tmp/build/Release/libnc_fixture_decoder.dylib"
  rmdir "$tmp/build/Release/.deps" "$tmp/build/Release/obj.target" 2>/dev/null || true
  rmdir "$tmp/build/Release" "$tmp/build" "$tmp"
}
trap cleanup EXIT

printf '%s\n' 'int common(void) { return 42; }' > "$tmp/common.c"
printf '%s\n' 'int common(void); int decoder(void) { return common(); }' > "$tmp/decoder.c"
printf '%s\n' 'int decoder(void); int main(void) { return decoder() != 42; }' > "$tmp/main.c"

clang -dynamiclib "$tmp/common.c" -o "$tmp/libnc_fixture_common.dylib" \
  -Wl,-install_name,@rpath/libnc_fixture_common.dylib
clang -dynamiclib "$tmp/decoder.c" -o "$tmp/libnc_fixture_decoder.dylib" \
  -L"$tmp" -lnc_fixture_common -Wl,-install_name,"$tmp/libnc_fixture_decoder.dylib"
mkdir -p "$tmp/build/Release/.deps" "$tmp/build/Release/obj.target"
clang "$tmp/main.c" -o "$tmp/build/Release/canvas.node" \
  -L"$tmp" -lnc_fixture_decoder -Wl,-rpath,"$tmp"

(
  cd "$tmp"
  . "$script_dir/bundle.sh"
  rm "$tmp/libnc_fixture_common.dylib" "$tmp/libnc_fixture_decoder.dylib"
  ./build/Release/canvas.node
)
