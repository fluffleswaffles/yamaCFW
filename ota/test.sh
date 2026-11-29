#!/usr/bin/env bash
# host tests of the shared client core (c/e6ota.c) against the server tool
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
CC="${CC:-cc} -O2 -Wall -Wextra -Werror"
fail(){ echo "FAIL: $*"; exit 1; }

# sha512: lengths around the block edges, random chunking
$CC -o "$T/sha" "$HERE/c/test_sha.c" "$HERE/c/e6ota.c" "$HERE/c/tweetnacl.c" -Wno-sign-compare -Wno-unused-parameter
for len in 0 1 111 112 113 127 128 129 239 240 255 256 257 1000 4096; do
	for seed in 1 2 3; do
		want=$(python3 -c "import hashlib,sys; l,s=int(sys.argv[1]),int(sys.argv[2]); print(hashlib.sha512(bytes((k*131+s)&255 for k in range(l))).hexdigest())" $len $seed)
		[ "$("$T/sha" $len $seed)" = "$want" ] || fail "sha512 len $len seed $seed"
	done
done
echo "ok sha512 (45 cases)"

# a release, signed by the server tool, checked by the client core
python3 "$HERE/server/e6ota.py" keygen "$T/key" >/dev/null
python3 "$HERE/server/e6ota.py" keygen "$T/other" >/dev/null
head -c 3000000 /dev/urandom > "$T/Image"
head -c 5391 /dev/urandom > "$T/e6.dtb"
python3 "$HERE/server/e6ota.py" publish --key "$T/key/e6ota.key" --version "test 1" "$T/www" "$T/Image" "$T/e6.dtb" >/dev/null
$CC -Wno-sign-compare -Wno-unused-parameter -o "$T/verify" "$HERE/c/e6ota_verify.c" "$HERE/c/e6ota.c" "$HERE/c/tweetnacl.c" "$T/key/e6ota_key.c"
$CC -Wno-sign-compare -Wno-unused-parameter -o "$T/verify-other" "$HERE/c/e6ota_verify.c" "$HERE/c/e6ota.c" "$HERE/c/tweetnacl.c" "$T/other/e6ota_key.c"
S=$(sed -n 's/^serial //p' "$T/www/manifest")
"$T/verify" "$T/www/manifest" "$T/www/$S" >/dev/null || fail "a good release"
python3 "$HERE/server/e6ota.py" verify --pub "$T/key/e6ota.pub" "$T/www" >/dev/null || fail "server verify"
echo "ok good release verifies (serial $S)"

expect(){ # expect CODE MESSAGE cmd...
	local code=$1 what=$2; shift 2
	set +e; "$@" >/dev/null 2>"$T/err"; local r=$?; set -e
	[ $r = $code ] || fail "$what: exit $r ($(cat "$T/err"))"
	echo "ok $what: $(sed 's/.*: //' "$T/err")"
}
expect 1 "wrong key" "$T/verify-other" "$T/www/manifest"
cp "$T/www/manifest" "$T/m"; python3 - "$T/m" <<'PY'
import sys; p=sys.argv[1]; d=bytearray(open(p,'rb').read()); i=d.index(b"version ")+8; d[i]^=1; open(p,'wb').write(d)
PY
expect 1 "one manifest byte changed" "$T/verify" "$T/m"
mkdir -p "$T/bad"; cp "$T/www/$S/e6.dtb" "$T/bad/"; cp "$T/www/$S/Image" "$T/bad/"
python3 -c "import sys; p=sys.argv[1]; d=bytearray(open(p,'rb').read()); d[1234567]^=0x80; open(p,'wb').write(d)" "$T/bad/Image"
expect 1 "one Image bit changed" "$T/verify" "$T/www/manifest" "$T/bad"
head -c 2999999 "$T/www/$S/Image" > "$T/bad/Image"
expect 1 "Image one byte short" "$T/verify" "$T/www/manifest" "$T/bad"

# signed, but against the rules
sign(){ python3 - "$T/key/e6ota.key" "$1" <<'PY'
import sys
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
k=Ed25519PrivateKey.from_private_bytes(bytes.fromhex(open(sys.argv[1]).read().strip()))
body=sys.argv[2].encode().decode('unicode_escape').encode()
sys.stdout.buffer.write(body+b"sig "+k.sign(body).hex().encode()+b"\n")
PY
}
H=$(printf '%0128d' 0)
sign "e6ota 1\nserial 5\nversion x\nfile evil.exe 1 $H 5/evil.exe\n" > "$T/m"; expect 1 "a file name it doesn't install" "$T/verify" "$T/m"
sign "e6ota 1\nserial 5\nversion x\nfile Image 1 $H 5/Image\nfile Image 1 $H 5/Image\n" > "$T/m"; expect 1 "the same name twice" "$T/verify" "$T/m"
sign "e6ota 1\nserial 5\nversion x\nfile Image 1 $H ../../Image\n" > "$T/m"; expect 1 "a path out of the release" "$T/verify" "$T/m"
sign "e6ota 3\nserial 5\nversion x\nfile Image 1 $H 5/Image\n" > "$T/m"; expect 1 "a newer manifest format" "$T/verify" "$T/m"
sign "e6ota 1\nserial 5\nversion x\nfile Image 1 $H 5/Image\nfile e6bfix.exe 1 $H 5/e6bfix.exe\nfile e6bfix.ldd 1 $H 5/e6bfix.ldd\n" > "$T/m"; expect 1 "boot files in a format 1 manifest" "$T/verify" "$T/m"
sign "e6ota 2\nserial 5\nversion x\nfile Image 1 $H 5/Image\nfile e6bfix.exe 1 $H 5/e6bfix.exe\n" > "$T/m"; expect 1 "half the e6bfix pair" "$T/verify" "$T/m"
sign "e6ota 2\nserial 5\nversion x\nfile Image 1 $H 5/Image\nfile e6bfix.exe 1 $H 5/e6bfix.exe\nfile e6bfix.ldd 1 $H 5/e6bfix.ldd\n" > "$T/m"; expect 0 "format 2 with the pair" "$T/verify" "$T/m"
sign "e6ota 2\nserial 5\nversion x\nfile Image 1 $H 5/Image\n" > "$T/m"; expect 0 "format 2 without boot files" "$T/verify" "$T/m"
sign "e6ota 1\nserial 5\nversion x\nfile Image 1 $H 5/Image" > "$T/m"; expect 1 "a line without lf" "$T/verify" "$T/m"
sign "e6ota 1\nversion x\nfile Image 1 $H 5/Image\n" > "$T/m"; expect 1 "no serial" "$T/verify" "$T/m"
sign "e6ota 1\nserial 5\nversion x\nfile Image 1 $H 5/Image\n" > "$T/m"; expect 0 "a minimal valid one" "$T/verify" "$T/m"

# a release with e6bfix: manifest for the old clients, manifest.2 with the pair for the new
head -c 14000 /dev/urandom > "$T/e6bfix_0xe1000024.exe"
head -c 19000 /dev/urandom > "$T/e6bfix.ldd"
python3 "$HERE/server/e6ota.py" publish --key "$T/key/e6ota.key" --version "test 2" --bfix "$T/e6bfix_0xe1000024.exe" "$T/e6bfix.ldd" \
	"$T/www" "$T/Image" "$T/e6.dtb" >/dev/null
S2=$(sed -n 's/^serial //p' "$T/www/manifest")
[ "$S2" -gt "$S" ] && [ "$(sed -n 's/^serial //p' "$T/www/manifest.2")" = "$S2" ] || fail "both manifests at the new serial"
grep -q e6bfix "$T/www/manifest" && fail "boot files in the old clients' manifest"
"$T/verify" "$T/www/manifest.2" "$T/www/$S2" | grep -q "^file e6bfix.ldd 19000 " || fail "manifest.2 lists the ldd"
cmp -s "$T/www/$S2/e6bfix.exe" "$T/e6bfix_0xe1000024.exe" || fail "the exe published as e6bfix.exe"
python3 "$HERE/server/e6ota.py" verify --pub "$T/key/e6ota.pub" "$T/www" | grep -q "e6bfix.exe .* ok" || fail "server verify of manifest.2"
echo "ok release with e6bfix: manifest + manifest.2 (serial $S2)"
python3 "$HERE/server/e6ota.py" publish --key "$T/key/e6ota.key" --version "test 3" "$T/www" "$T/Image" "$T/e6.dtb" >/dev/null
"$T/verify" "$T/www/manifest.2" | grep -q e6bfix && fail "a release without e6bfix still lists it"
echo "ok a later release without e6bfix: manifest.2 has none"
echo "all ok"
