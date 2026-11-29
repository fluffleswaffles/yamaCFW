"""the cfw as a module: the files it adds to and replaces in a ROFS2, and
putting them onto any RM-609 ROFS2 (ours or someone's own firmware)"""

import hashlib
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
CFW = HERE.parent
sys.path.insert(0, str(HERE))
import fpsxtool  # noqa: E402  (puts boot-unlock/tools on the path)
import fpsx  # noqa: E402
import rofs  # noqa: E402

B = CFW / "build"
FORMAT = 1
# e6bfix.ldd is built against this kernel
CORE = "111.140.0058"
CORE_ROFS1 = 0x2b01000

ADD = {
	"/sys/bin/e6boot_0xe1000090.exe": B / "e6boot/e6boot_0xe1000090.exe",
	"/private/2000D75B/startup/0/e6boot.rsc": B / "e6boot/e6boot-z.rsc",
	"/private/2000D75B/startup/0/e6boot34.rsc": B / "e6boot/e6boot34-z.rsc",
	"/sys/bin/e6bfix_0xe1000024.exe": B / "e6bfix/e6bfix_0xe1000024.exe",
	"/sys/bin/e6bfix.ldd": B / "e6bfix/e6bfix.ldd",
	"/sys/bin/e6ota_0xe1000095.exe": B / "e6ota/e6ota_0xe1000095.exe",
	"/sys/bin/e6bfixup_0xe1000096.exe": B / "e6ota/e6bfixup_0xe1000096.exe",
	"/private/10003a3f/import/apps/e6ota_0xe1000095_reg.rsc":
		B / "e6ota/app/private/10003a3f/import/apps/e6ota_0xe1000095_reg.rsc",
	"/resource/apps/e6ota_0xe1000095_loc.rsc": B / "e6ota/app/resource/apps/e6ota_0xe1000095_loc.rsc",
}

VERSION = "/resource/e6cfw.version"
# e6cfw-4 and older have no e6cfw.version, only the menu
MARK = "/sys/bin/e6boot_0xe1000090.exe"

REPLACE = {
	"/resource/apps/Startup.mbm": B / "splash/Startup.mbm",
}
OPTIONAL = {"/resource/apps/Startup.mbm": "splash"}


def built(version):
	add = {p: src.read_bytes() for p, src in ADD.items()}
	add[VERSION] = version.encode() + b"\n"
	return {"version": version, "core": CORE,
	        "add": add, "replace": {p: src.read_bytes() for p, src in REPLACE.items()}}


def export(mod, dest):
	if dest.exists():
		raise SystemExit("already there: %s" % dest)
	lines = ["e6cfw-module %d" % FORMAT, "version %s" % mod["version"], "core %s" % mod["core"]]
	for verb in ("add", "replace"):
		for p, data in sorted(mod[verb].items(), key=lambda i: i[0].lower()):
			f = dest / "files" / p.lstrip("/")
			f.parent.mkdir(parents=True, exist_ok=True)
			f.write_bytes(data)
			opt = " " + OPTIONAL[p] if p in OPTIONAL else ""
			lines.append("%s %s %s%s" % (verb, hashlib.sha256(data).hexdigest(), p, opt))
	(dest / "module.txt").write_text("\n".join(lines) + "\n")


def load(src):
	lines = (src / "module.txt").read_text().splitlines()
	if lines[:1] != ["e6cfw-module %d" % FORMAT]:
		raise SystemExit("%s: not a format %d e6cfw module" % (src, FORMAT))
	mod = {"add": {}, "replace": {}}
	for line in lines[1:]:
		w = line.split()
		if w[0] in ("version", "core"):
			mod[w[0]] = w[1]
			continue
		if w[0] not in ("add", "replace") or len(w) not in (3, 4):
			raise SystemExit("module.txt: bad line: " + line)
		data = (src / "files" / w[2].lstrip("/")).read_bytes()
		if hashlib.sha256(data).hexdigest() != w[1]:
			raise SystemExit("module file doesn't match module.txt: " + w[2])
		mod[w[0]][w[2]] = data
	return mod


def read(tree, path):
	e = rofs.find(tree, path)
	return None if e is None or "children" in e else e.get("data")


def files(tree):
	return {p: e for p, e in rofs.walk(tree["root"]) if "children" not in e and rofs.kind(e) == "file"}


def apply(base_img, mod, keep=()):
	base = rofs.open_rofs(base_img)
	tree = rofs.open_rofs(base_img)
	again = read(base, VERSION) is not None or read(base, MARK) is not None
	replace = {p: d for p, d in mod["replace"].items() if OPTIONAL.get(p) not in keep}
	for path, data in mod["add"].items():
		if rofs.find(tree, path) is not None and not again:
			raise SystemExit("already in the base: " + path)
		rofs.put(tree, path, data)
	for path, data in replace.items():
		if rofs.find(tree, path) is None:
			raise SystemExit("not in the base: " + path)
		rofs.put(tree, path, data)
	new_img = bytes(rofs.build_rofs(tree))

	new = rofs.open_rofs(new_img)
	old_files, new_files = files(base), files(new)
	ours = {p.lower() for p in list(replace) + list(mod["add"])}
	for p in old_files:
		if p.lower() not in ours and read(base, p) != read(new, p):
			raise SystemExit("base file changed: " + p)
	added = sorted(set(new_files) - set(old_files), key=str.lower)
	want = sorted((p for p in mod["add"] if read(base, p) is None), key=str.lower)
	if [p.lower() for p in added] != [p.lower() for p in want]:
		raise SystemExit("unexpected file set: %s" % added)
	def others(t):
		return sorted((p.lower(), rofs.kind(e), e.get("copies", 1)) for p, e in rofs.walk(t["root"])
		              if "children" not in e and rofs.kind(e) != "file")
	if others(base) != others(new):
		raise SystemExit("hidden/reference entries changed")
	for path, data in list(mod["add"].items()) + list(replace.items()):
		if read(new, path) != data:
			raise SystemExit("added file reads back wrong: " + path)

	report = ["base  %d files, %d bytes" % (len(old_files), base["image_size"]),
	          "built %d files, %d bytes (+%d)" % (len(new_files), new["image_size"],
	                                              new["image_size"] - base["image_size"])]
	if again:
		v = read(base, VERSION)
		report.append("  the base already had an e6cfw (%s), its files replaced"
		              % (v.decode(errors="replace").strip() if v else "4 or older"))
	for p in sorted(mod["add"], key=str.lower):
		report.append("  %s %-45s %7d" % ("+" if p in want else "~", p, len(read(new, p))))
	for p in sorted(replace, key=str.lower):
		report.append("  ~ %-45s %7d (was %d)" % (p, len(replace[p]), len(read(base, p))))
	for p in sorted(set(mod["replace"]) - set(replace), key=str.lower):
		report.append("  = %-45s kept as the base has it" % p)
	return new_img, report


def core_version(path):
	f = fpsx.Fpsx.read(path)
	recs = [r for r in f.records if r.kind == 0x17]
	img = bytearray(b"\xff" * max(r.address + len(r.payload) for r in recs))
	for r in recs:
		img[r.address:r.address + len(r.payload)] = r.payload
	try:
		tree = rofs.open_rofs(bytes(img[CORE_ROFS1:]))
	except rofs.RofsError:
		return None
	sw = read(tree, "/resource/versions/sw.txt")
	if sw is None:
		return None
	text = sw.decode("utf-16") if sw[:2] == b"\xff\xfe" else sw.decode(errors="replace")
	return text.replace("\\n", "\n").splitlines()[0].strip()
