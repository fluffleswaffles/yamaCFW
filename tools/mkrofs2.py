#!/usr/bin/env python3

import hashlib
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CFW = HERE.parent
sys.path.insert(0, str(HERE))
import fpsxtool  # noqa: E402  (puts boot-unlock/tools on the path)
import fpsx  # noqa: E402
import rofs  # noqa: E402

BASE = CFW.parents[1] / "firmware/cfw-rm609/RM-609/RM-609_111.140.0058_43.01_Americas_QW3_79_prd.rofs2.fpsx"
B = CFW / "build"

ADD = {
	"/sys/bin/e6boot_0xe1000090.exe": B / "e6boot/e6boot_0xe1000090.exe",
	"/private/2000D75B/startup/0/e6boot.rsc": B / "e6boot/e6boot-z.rsc",
	"/private/2000D75B/startup/0/e6boot34.rsc": B / "e6boot/e6boot34-z.rsc",
	"/sys/bin/e6bfix_0xe1000024.exe": B / "e6bfix/e6bfix_0xe1000024.exe",
	"/sys/bin/e6bfix.ldd": B / "e6bfix/e6bfix.ldd",
	"/sys/bin/e6ota_0xe1000095.exe": B / "e6ota/e6ota_0xe1000095.exe",
	"/private/10003a3f/import/apps/e6ota_0xe1000095_reg.rsc":
		B / "e6ota/app/private/10003a3f/import/apps/e6ota_0xe1000095_reg.rsc",
	"/resource/apps/e6ota_0xe1000095_loc.rsc": B / "e6ota/app/resource/apps/e6ota_0xe1000095_loc.rsc",
}

VERSION = "/resource/e6cfw.version"

# base files the cfw replaces
REPLACE = {
	"/resource/apps/Startup.mbm": B / "splash/Startup.mbm",
}


def read(tree, path):
	e = rofs.find(tree, path)
	return None if e is None or "children" in e else e.get("data")


def files(tree):
	return {p: e for p, e in rofs.walk(tree["root"]) if "children" not in e and rofs.kind(e) == "file"}


def main():
	out = Path(sys.argv[1]) if len(sys.argv) > 1 else CFW / "out/rofs2-e6cfw.fpsx"
	# the cfw's own number, e6ota tells people about a newer one
	version = (sys.argv[2] if len(sys.argv) > 2 else "0").encode() + b"\n"
	base_fpsx = fpsx.Fpsx.read(BASE)
	base_img, _ = fpsxtool.extract(base_fpsx)
	base = rofs.open_rofs(base_img)
	tree = rofs.open_rofs(base_img)
	for path, src in ADD.items():
		if rofs.find(tree, path) is not None:
			raise SystemExit("already in the base: " + path)
		rofs.put(tree, path, src.read_bytes())
	rofs.put(tree, VERSION, version)
	for path, src in REPLACE.items():
		if rofs.find(tree, path) is None:
			raise SystemExit("not in the base: " + path)
		rofs.put(tree, path, src.read_bytes())
	new_img = bytes(rofs.build_rofs(tree))

	new = rofs.open_rofs(new_img)
	old_files, new_files = files(base), files(new)
	replaced = {p.lower() for p in REPLACE}
	for p in old_files:
		if p.lower() in replaced:
			continue
		a, b = read(base, p), read(new, p)
		if a != b:
			raise SystemExit("base file changed: " + p)
	added = sorted(set(new_files) - set(old_files), key=str.lower)
	want = sorted(list(ADD) + [VERSION], key=str.lower)
	if [p.lower() for p in added] != [p.lower() for p in want]:
		raise SystemExit("unexpected file set: %s" % added)
	def others(t):
		return sorted((p.lower(), rofs.kind(e), e.get("copies", 1)) for p, e in rofs.walk(t["root"])
		              if "children" not in e and rofs.kind(e) != "file")
	if others(base) != others(new):
		raise SystemExit("hidden/reference entries changed")
	for path, src in list(ADD.items()) + list(REPLACE.items()):
		if read(new, path) != src.read_bytes():
			raise SystemExit("added file reads back wrong: " + path)

	out.parent.mkdir(parents=True, exist_ok=True)
	fpsxtool.pack(BASE, new_img, out)
	back, _ = fpsxtool.extract(fpsx.Fpsx.read(out))
	if back.rstrip(b"\xff") != new_img.rstrip(b"\xff"):
		raise SystemExit("packed fpsx doesn't hold the built image")
	print("base  %d files, %d bytes" % (len(old_files), base["image_size"]))
	print("built %d files, %d bytes (+%d)" % (len(new_files), new["image_size"], new["image_size"] - base["image_size"]))
	for p in want:
		print("  + %-45s %7d" % (p, len(read(new, p))))
	for p in sorted(REPLACE, key=str.lower):
		print("  ~ %-45s %7d (was %d)" % (p, len(REPLACE[p].read_bytes()), len(read(base, p))))
	print("%s %d bytes sha1 %s" % (out, out.stat().st_size, hashlib.sha1(out.read_bytes()).hexdigest()))


if __name__ == "__main__":
	main()
