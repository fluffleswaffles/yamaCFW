#!/usr/bin/env bash
# the symbian sources the headers come from (tools/mkgstage.py)
set -e
REF="$(cd "$(dirname "$0")/.." && pwd)/ref"
mkdir -p "$REF"
while read -r name sha; do
	[ -n "$name" ] || continue
	d="$REF/$name"
	if [ "$(git -C "$d" rev-parse HEAD 2>/dev/null)" = "$sha" ]; then continue; fi
	echo ">> ref/$name"
	rm -rf "$d"
	git init -q "$d"
	git -C "$d" remote add origin "https://github.com/SymbianSource/oss.FCL.sf.os.$name"
	git -C "$d" fetch -q --depth 1 origin "$sha"
	git -C "$d" checkout -q FETCH_HEAD
done <<'LIST'
graphics ff133bc50e6158bfb08cc093b0f0055321dcde99
textandloc 59666d6704fee305b0fdd74974f7b4f42659c6a6
devicesrv ce33ac3d46a302f839e326636a065bd35a6406e4
persistentdata ef8baa21cee9cd1e214e1a7986595c60b3a63271
ossrv 1e9520caca186c601dd9768449b86bc72be39a22
cellularsrv d33b71b9b498e69cb71c0a1a1f4b5221181dbb9e
commsfw bc8ac1a6d5273cbfa7852bbb8ce27d6ddc076984
networkingsrv b283ce17f27f4a95f37cdb38c6ce79d38ae6ebf9
LIST
