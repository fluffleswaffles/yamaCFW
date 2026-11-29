# shared bits for the cfw's symbian exes. every exe needs a CTrapCleanup::New()
# first: wserv and etel use the cleanup stack inside (E32USER-CBase 69 without).
# source it, then
#   symexe NAME UID3 CAPS SRC "LIBS"     -> $OUT/NAME_0xUID.exe
#   symsis NAME UID3                     -> $OUT/NAME.sis (the exe on C:)
# LIBS: any of EUSER EFSRV WS32 GDI FBSCLI ESOCK ETEL ETELMM ETELPCKT STARTERCLIENT CENTRALREPOSITORY
# same toolchain and startup objects as work/symctl/build.sh. headers: kernelhwsrv
# from the submodule's git objects (git archive, read only, the checkout is empty
# here), the sf.os.* clones in ref/ (tools/fetchref.sh) staged by tools/mkgstage.py
set -e
CFW="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ROOT="$(cd "$CFW/../.." && pwd)"
# ensymble and mkappreg are python2. on a host without it, run them in the
# python 2.7 image with the tree at the same path (the symbian-build container
# has python2, so this is only for running the build on the host)
if ! command -v python2 >/dev/null 2>&1; then
	ENGINE="${CONTAINER_ENGINE:-$(command -v podman || command -v docker)}"
	[ -n "$ENGINE" ] || { echo "python2 is needed, and neither podman nor docker is here" >&2; exit 1; }
	OPTS=""
	[ "$(basename "$ENGINE")" = podman ] && OPTS="--userns=keep-id"
	mkdir -p "$CFW/build/bin"
	cat > "$CFW/build/bin/python2" <<EOF
#!/usr/bin/env bash
exec "$ENGINE" run --rm $OPTS --security-opt label=disable -v "$ROOT:$ROOT" -w "\$PWD" docker.io/library/python:2.7 python "\$@"
EOF
	chmod +x "$CFW/build/bin/python2"
	export PATH="$CFW/build/bin:$PATH"
fi
KH="$CFW/build/kernelhwsrv"
if [ ! -f "$KH/kernel/eka/include/e32std.h" ]; then
	commit="$(git -C "$ROOT" ls-tree HEAD symbian/oss.FCL.sf.os.kernelhwsrv | awk '{print $3}')"
	mkdir -p "$KH"
	git --git-dir="$ROOT/.git/modules/symbian/oss.FCL.sf.os.kernelhwsrv" archive "$commit" \
		kernel/eka userlibandfileserver/fileserver/inc | tar -x -C "$KH"
fi
EKA="$KH/kernel/eka"
WT="$ROOT/work/tools/symbian"
E2E="${E2E:-$WT/elf2e32_next}"
export ENSYMBLE="${ENSYMBLE:-$WT/ensymble/ensymble.py}"
GCCE="${GCCE:-$ROOT/tools/gcce/arm-2012.03/bin/arm-none-symbianelf}"
DRV="$ROOT/driver"
SYMCTL="$ROOT/work/symctl"
REF="$CFW/ref"
# own copy of driver/mkstage.sh's header tree (driver/stage links into the empty submodule)
STAGE="$CFW/build/stage"
# a stage copied from another path has links pointing there: rebuild it
if [ ! -e "$STAGE/exec_user.h" ] || [ ! -e "$STAGE/e32std.h" ]; then
	INCD="$EKA/include"
	rm -rf "$STAGE"; mkdir -p "$STAGE"
	(cd "$INCD" && find . -type f \( -name '*.h' -o -name '*.inl' \)) | while read -r f; do
		f="${f#./}"; mkdir -p "$STAGE/$(dirname "$f")"; ln -s "$INCD/$f" "$STAGE/$f"
	done
	for d in kernel memmodel nkern; do
		for f in "$INCD"/*.h "$INCD"/*.inl; do
			b="$(basename "$f")"; [ -e "$STAGE/$d/$b" ] || ln -s "$f" "$STAGE/$d/$b"
		done
	done
	perl "$EKA/kernel/genexec.pl" -i "$EKA/kernel/execs.txt" -e "$STAGE/exec_enum.h" \
		-u "$STAGE/exec_user.h" -k "$STAGE/kernel/exec_kernel.h"
fi
# efsrv's import library from the full def: driver/import's EFSRV.dso only
# carries a subset (no RFs::FinaliseDrive)
EFSRVDEF="$CFW/build/efsrvu.def"
if [ ! -f "$EFSRVDEF" ]; then
	commit="$(git -C "$ROOT" ls-tree HEAD symbian/oss.FCL.sf.os.kernelhwsrv | awk '{print $3}')"
	git --git-dir="$ROOT/.git/modules/symbian/oss.FCL.sf.os.kernelhwsrv" show \
		"$commit:userlibandfileserver/fileserver/eabi/efsrvu.def" > "$EFSRVDEF"
fi
GSTAGE="$CFW/build/gstage"
[ -f "$GSTAGE/etelmm.h" ] || python3 "$CFW/tools/mkgstage.py"

CXX="$GCCE-g++"; LD="$GCCE-ld"
LIBGCC="$("$CXX" -march=armv5t -print-libgcc-file-name)"
LDFLAGS=(--target1-abs --no-undefined -nostdlib -shared -Ttext 0x8000 -Tdata 0x400000 --default-symver)

# def file + dll name per import lib. ws32's ordinals match what the old agent read
# out of the e6's rom (Connect 70, CaptureKey 132/133, CancelCaptureKey 141)
declare -A LIBDEF=(
	[DRTAEABI]="$SYMCTL/drtaeabi/drtaeabiu.def drtaeabi"
	[WS32]="$REF/graphics/windowing/windowserver/eabi/WS322U.DEF ws32"
	[GDI]="$REF/graphics/graphicsdeviceinterface/gdi/eabi/GDI2U.def gdi"
	[FBSCLI]="$REF/graphics/fbs/fontandbitmapserver/eabi/FBSCLI2U.DEF fbscli"
	[ESOCK]="$REF/commsfw/datacommsserver/esockserver/eabi/esockU.DEF esock"
	[ETEL]="$REF/cellularsrv/telephonyserver/etelserverandcore/eabi/ETelU.DEF etel"
	[ETELMM]="$REF/cellularsrv/telephonyserver/etelmultimode/eabi/ETelmmU.DEF etelmm"
	[ETELPCKT]="$REF/cellularsrv/telephonyserver/etelpacketdata/eabi/EtelpcktU.def etelpckt"
	[STARTERCLIENT]="$SYMCTL/starterclient/starterclientu.def starterclient"
	[CENTRALREPOSITORY]="$REF/persistentdata/persistentstorage/centralrepository/eabi/CENTRALREPOSITORYU.DEF centralrepository"
)

# symexe NAME UID3 CAPS "SRC..." "LIBS" [STACK] [HEAP min,max]
# SRC: the first is the exe's c++ source, the rest c++ or plain c (.c, built
# freestanding: no euser headers, no libc). every source's folder is on the
# include path
symexe(){
	local name=$1 uid=$2 caps=$3 src=$4 libs=$5 stack=${6:-0x5000} heap=${7:-}
	local uhex=${uid#0x} out="$OUT"
	mkdir -p "$out"
	echo "" > "$out/variant_dummy.h"
	local srcs=($src) dirs=() s
	for s in "${srcs[@]}"; do dirs+=(-I"$(dirname "$s")"); done
	local inc=("${dirs[@]}" -I"$STAGE" -I"$STAGE/kernel" -I"$STAGE/kernel/arm" -I"$STAGE/nkern" -I"$STAGE/nkern/arm"
		-I"$STAGE/memmodel" -I"$STAGE/memmodel/epoc" -I"$EKA/compsupp/gcce" -I"$EKA/compsupp/symcpp"
		-I"$KH/userlibandfileserver/fileserver/inc" -I"$GSTAGE" -I"$SYMCTL/c32" -I"$out")
	local common=(-c -march=armv5t -mthumb-interwork -mapcs -msoft-float
		-nostdinc -fno-exceptions -fno-rtti -fshort-wchar -fno-unit-at-a-time -O2
		-D__SYMBIAN32__ -D__GCCE__ -D__EABI__ -D__MARM__ -D__MARM_ARMV5__ -D__MARM_ARMV6__
		-D__EPOC32__ -D__GCC32__ -D__SUPPORT_CPP_EXCEPTIONS__ -D__GCCV3__ -D__PRODUCT_INCLUDE__='<variant_dummy.h>'
		-include gcce.h -include "$DRV/gcce_post.h" "${inc[@]}" -D_UNICODE)
	# a failed compile must not leave the old .o (or exe) to be used again
	local objs=() o
	for s in "${srcs[@]}"; do
		o="$out/src-$(basename "${s%.*}").o"
		[ "$s" = "${srcs[0]}" ] && o="$out/$name.o"
		rm -f "$o" "$out/${name}_0x$uhex.exe"
		if [ "${s##*.}" = c ]; then
			"$GCCE-gcc" -c -march=armv5t -mthumb-interwork -mapcs -msoft-float -O2 -nostdinc \
				-ffreestanding -fno-builtin -fno-tree-loop-distribute-patterns "${dirs[@]}" \
				-o "$o" "$s" 2>&1 | grep -E "error|Error" || true
		else
			$CXX "${common[@]}" -o "$o" "$s" 2>&1 | grep -E "error|Error" || true
		fi
		[ -f "$o" ] || { echo "$name: $(basename "$s"): compile failed" >&2; return 1; }
		objs+=("$o")
	done
	[ -f "$out/exe_start.o" ] || $CXX "${common[@]}" -I"$EKA/include" -o "$out/exe_start.o" "$SYMCTL/exe_start.cpp" 2>/dev/null
	[ -f "$out/uc_exe_cia.o" ] || $CXX "${common[@]}" -x c++ -o "$out/uc_exe_cia.o" "$EKA/euser/epoc/arm/uc_exe.cia" 2>/dev/null
	cp "$DRV/import/EUSER.dso" "$out/"
	[ -f "$out/EFSRV.dso" ] || (cd "$out" && "$E2E" --targettype=IMPLIB --definput="$EFSRVDEF" \
		--dso=EFSRV.dso --linkas="efsrv{000a0000}.dll" >/dev/null)
	local dsos=("$out/EUSER.dso")
	for l in $libs DRTAEABI; do
		[ "$l" = EUSER ] && continue
		if [ "$l" = EFSRV ]; then dsos+=("$out/EFSRV.dso"); continue; fi
		read -r def dll <<<"${LIBDEF[$l]}"
		[ -f "$out/$l.dso" ] || (cd "$out" && "$E2E" --targettype=IMPLIB --definput="$def" \
			--dso="$l.dso" --linkas="$dll{000a0000}.dll" >/dev/null)
		dsos+=("$out/$l.dso")
	done
	$LD "${LDFLAGS[@]}" --entry _E32Startup -u _E32Startup "${objs[@]}" "$out/exe_start.o" \
		"$out/uc_exe_cia.o" "${dsos[@]}" "$LIBGCC" -o "$out/$name.elf"
	"$E2E" --elfinput="$out/$name.elf" --output="$out/${name}_0x$uhex.exe" \
		--targettype=EXE --uid1=0x1000007a --uid2=0x100039ce --uid3="$uid" \
		--linkas="${name}_0x$uhex{000a0000}[$uhex].exe" --libpath="$out" \
		--capability="$caps" --compressionmethod=none --stack="$stack" ${heap:+--heap=$heap} >/dev/null
	ls -la "$out/${name}_0x$uhex.exe"
}

# symsis NAME UID3 [extra approot dir]
symsis(){
	local name=$1 uid=$2 extra=$3 uhex=${2#0x} w="$OUT/$1-sis"
	rm -rf "$w"
	mkdir -p "$w/approot/sys/bin"
	cp "$OUT/${name}_0x$uhex.exe" "$w/approot/sys/bin/"
	[ -n "$extra" ] && cp -r "$extra"/. "$w/approot/"
	cp "$DRV/sis/cert.pem" "$DRV/sis/key_trad.pem" "$w/"
	(cd "$w" && bash "$ROOT/tools/ensymble.sh" simplesis \
		-u "$uid" --drive=C -c "$name" -a cert.pem -k key_trad.pem -p "" approot "$name.sis" >/dev/null)
	cp "$w/$name.sis" "$OUT/$name.sis"
	ls -la "$OUT/$name.sis"
}
