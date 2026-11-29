#!/usr/bin/env bash
# e6bfix (linux/stage0/symbian-loader, RB_IMAGE_BOOT) for the cfw's rofs2
set -e
CFW="$(cd "$(dirname "$0")/.." && pwd)"
ROOT="$(cd "$CFW/../.." && pwd)"
B="$CFW/build"
source "$CFW/tools/symbuild.sh" # kernelhwsrv + the header stage

sub(){ git -C "$ROOT" ls-tree HEAD "$1" | awk '{print $3}'; }
gitdir(){ echo "$ROOT/.git/modules/$1"; }

# modemadaptation's iscapi headers
ISC="$B/modemadaptation"
if [ ! -f "$ISC/connectivitylayer/isce/iscapi_dll/inc/iscapi.h" ]; then
	mkdir -p "$ISC"
	git --git-dir="$(gitdir symbian/FCL.sf.incubator.modemadaptation)" archive \
		"$(sub symbian/FCL.sf.incubator.modemadaptation)" connectivitylayer/isce/iscapi_dll/inc | tar -x -C "$ISC"
fi

# a copy of the loader tree, laid out the way build_app.sh looks around it
R="$B/e6bfix-root"
rm -rf "$R"
mkdir -p "$R/linux/kernel/linux"
cp -a "$ROOT/linux/stage0" "$R/linux/"
ln -s "$ROOT/linux/boot" "$R/linux/boot"
ln -s "$ROOT/driver" "$R/driver"
ln -s "$ROOT/tools" "$R/tools"
git --git-dir="$(gitdir linux/kernel/linux)" archive "$(sub linux/kernel/linux)" include/linux/rapuyama_identity.h | tar -x -C "$R/linux/kernel/linux"

(cd "$R/linux/stage0/symbian-loader" && \
	KH="$KH" STAGE="$STAGE" ISC_INC="$ISC/connectivitylayer/isce/iscapi_dll/inc" \
	E2E="$E2E" ENSYMBLE="$ENSYMBLE" GCCE="$GCCE" RB_DEFS=-DRB_IMAGE_BOOT \
	RB_BUILD_ROOT="$R/out" RB_SIS_OUT="$R/out" \
	./build_app.sh e6bfix boot_app.cpp 0xe1000024) 2>&1 | grep -E "^>>|error:" || true
mkdir -p "$B/e6bfix"
cp "$R/out/e6bfix/e6bfix_0xe1000024.exe" "$R/out/e6bfix/e6bfix.ldd" "$R/out/e6bfix.sis" "$B/e6bfix/"
grep -q "hold: holding" "$B/e6bfix/e6bfix_0xe1000024.exe" || { echo "e6bfix without hold mode: is linux/stage0 up to date?" >&2; exit 1; }
ls -la "$B/e6bfix"
