#!/usr/bin/env bash
# builds the whole cfw from scratch into a flash set:
#   ./build.sh [NAME]      -> out/NAME (default: the next free out/e6cfw-N)
# see README.md for what it needs around it
set -eo pipefail
cd "$(dirname "$0")"
BASE=../../firmware/cfw-rm609/RM-609/RM-609_111.140.0058_43.01_Americas_QW3_79_prd.rofs2.fpsx

# the boot animation needs Pillow; a dev python (pyenv) may not have it
PY3="$(command -v python3)"
if ! "$PY3" -c 'import PIL' 2>/dev/null; then
	for p in /usr/bin/python3 /usr/bin/python3.[0-9]*; do
		case "$p" in *-*) continue ;; esac
		[ -x "$p" ] && "$p" -c 'import PIL' 2>/dev/null && { PY3="$p"; break; }
	done
fi
"$PY3" -c 'import PIL' 2>/dev/null || { echo "build.sh: python3 with Pillow is needed (pip install pillow)" >&2; exit 1; }

echo "== reference sources"
tools/fetchref.sh
echo "== e6boot (boot menu, linux handoff)"
bash src/e6boot/build.sh | grep -E "\.exe$|\.rsc|\.sis$"
echo "== e6ota (Linux update; the key: ota/key/e6ota_key.c or E6OTA_KEY)"
bash src/e6ota/build.sh | grep -E "\.exe$|\.sis$"
echo "== e6bfix (linux/stage0)"
tools/mke6bfix.sh | grep -E "^>>|\.exe$|\.ldd$"
echo "== boot animation"
mkdir -p build/splash
"$PY3" tools/mkstartup.py "$BASE" assets/logo.png build/splash/Startup.mbm
echo "== rofs2, uda, flash set"
python3 tools/package.py "$@"
