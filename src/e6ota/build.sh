#!/usr/bin/env bash
# e6ota: the "Linux update" app, its registration, a sis for testing from C:, and e6bfixup
# the key: ota/key/e6ota_key.c, or E6OTA_KEY=<dir with it>. the server: ota/server.url, or E6OTA_URL
HERE="$(cd "$(dirname "$0")" && pwd)"
CFW="$(cd "$HERE/../.." && pwd)"
OUT="$CFW/build/e6ota"
source "$CFW/tools/symbuild.sh"
source "$CFW/ota/url.sh"
KEY="${E6OTA_KEY:-$CFW/ota/key}"
[ -f "$KEY/e6ota_key.c" ] || { echo "e6ota: no $KEY/e6ota_key.c (ota/server/e6ota.py keygen)" >&2; exit 1; }
URL="$(e6ota_url)" || exit 1
mkdir -p "$OUT"
echo "const char e6ota_url[] = \"$URL\";" > "$OUT/e6ota_url.c"
echo "e6ota: server $URL"

symexe e6ota 0xe1000095 NetworkServices+NetworkControl+DiskAdmin+SwEvent \
	"$HERE/e6ota_app.cpp $CFW/ota/c/e6ota.c $CFW/ota/c/tweetnacl.c $KEY/e6ota_key.c $OUT/e6ota_url.c" \
	"EFSRV WS32 GDI ESOCK" 0x5000 0x1000,0x200000

# writes C:\sys\bin, so nothing but euser + efsrv may come in
symexe e6bfixup 0xe1000096 TCB+AllFiles \
	"$HERE/e6bfixup_app.cpp $CFW/ota/c/e6ota.c $CFW/ota/c/tweetnacl.c $KEY/e6ota_key.c" "EFSRV"

A="$OUT/app"
rm -rf "$A"
mkdir -p "$A/private/10003a3f/import/apps" "$A/resource/apps"
python2 "$CFW/tools/mkappreg.py" "$WT/ensymble" e1000095 e6ota_0xe1000095 "Linux update" "$A"
mv "$A/e6ota_0xe1000095_reg.rsc" "$A/private/10003a3f/import/apps/"
mv "$A/e6ota_0xe1000095_loc.rsc" "$A/resource/apps/"
symsis e6ota 0xe1000095 "$A"
