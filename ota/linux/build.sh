#!/usr/bin/env bash
# the linux client: e6ota-verify (armv6 musl static) + e6-update + e6ota.url (for /etc) -> build/ota/linux/
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
CFW="$(cd "$HERE/../.." && pwd)"
TOP="$(cd "$CFW/../.." && pwd)"
KEY="${1:?usage: build.sh KEYDIR (with e6ota_key.c, from e6ota.py keygen)}"
OUT="$CFW/build/ota/linux"
source "$CFW/ota/url.sh"
URL="$(e6ota_url)"
SYSROOT="$TOP/work/sysroot-alpine"
"$TOP/linux/initramfs/sysroot.sh" "$SYSROOT" >/dev/null
mkdir -p "$OUT"
clang --target=armv6-alpine-linux-musleabihf -march=armv6kz -mfloat-abi=hard \
	-mfpu=vfp --sysroot="$SYSROOT" --ld-path=/usr/bin/arm-linux-gnu-ld \
	-static -O2 -Wall -Wextra -Werror -Wno-sign-compare -Wno-unused-parameter \
	-o "$OUT/e6ota-verify" "$CFW/ota/c/e6ota_verify.c" "$CFW/ota/c/e6ota.c" \
	"$CFW/ota/c/tweetnacl.c" "$KEY/e6ota_key.c"
cp "$HERE/e6-update" "$OUT/"
echo "$URL" > "$OUT/e6ota.url"
ls -la "$OUT"
