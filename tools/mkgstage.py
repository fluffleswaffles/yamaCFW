# epoc32/include-like header tree for the symbian sf.os.* trees in ../ref.
# 1. what each BLD.INF's PRJ_EXPORTS puts under epoc32/include (the real paths)
# 2. everything else by lowercase name, as a fallback (case-insensitive includes)
import os
import re

here = os.path.dirname(os.path.abspath(__file__))
ref = os.path.join(here, "..", "ref")
out = os.path.join(here, "..", "build", "gstage")
REPOS = ("graphics", "textandloc", "devicesrv", "persistentdata", "ossrv", "cellularsrv", "commsfw", "networkingsrv")
SKIP = ("test", "tsrc", "winscw", "tef", "example", ".git", "doc")
HDR = (".h", ".inl", ".hrh", ".rh", ".pan")
n = 0


def skipped(base, d):
	# by path component, not substring: "/doc" would also match /home/*/Documents
	rel = os.path.relpath(d, base).split(os.sep)
	return any(x.lower() in SKIP for x in rel)


def link(src, rel):
	global n
	dst = os.path.join(out, rel.lower())
	if os.path.lexists(dst) and not os.path.exists(dst):
		os.unlink(dst)  # a stale link (the tree was moved/copied)
	if os.path.lexists(dst) or not os.path.isfile(src):
		return
	os.makedirs(os.path.dirname(dst), exist_ok=True)
	os.symlink(os.path.abspath(src), dst)
	n += 1


def find_ci(base, rel):
	parts = [p for p in rel.replace("\\", "/").split("/") if p not in ("", ".")]

	def walk(cur, i):
		if i == len(parts):
			return cur if os.path.isfile(cur) else None
		if parts[i] == "..":
			return walk(os.path.dirname(cur), i + 1)
		try:
			names = os.listdir(cur)
		except OSError:
			return None
		for x in names:
			if x.lower() == parts[i].lower():
				hit = walk(os.path.join(cur, x), i + 1)
				if hit:
					return hit
		return None
	return walk(base, 0)


macro = re.compile(r"(?:SYMBIAN_)?(?:OS|MW|APP)_LAYER_(?:PUBLIC|PLATFORM|SDK|DOMAIN)?_?EXPORT_PATH\(([^)]*)\)", re.I)
for r in REPOS:
	base = os.path.join(ref, r)
	for d, ds, fs in os.walk(base):
		if skipped(base, d):
			continue
		for f in fs:
			if f.lower() != "bld.inf":
				continue
			section = None
			for line in open(os.path.join(d, f), errors="replace"):
				line = line.split("//")[0].strip()
				if line.upper().startswith("PRJ_"):
					section = line.upper()
					continue
				if section != "PRJ_EXPORTS" or not line or line.startswith("#"):
					continue
				parts = line.split()
				if len(parts) < 2 or not parts[0].lower().endswith(HDR):
					continue
				dst = " ".join(parts[1:])
				m = macro.search(dst)
				if m:
					dst = m.group(1)
				elif "epoc32/include/" in dst.lower().replace("\\", "/"):
					dst = dst.replace("\\", "/")
					dst = dst[dst.lower().index("epoc32/include/") + len("epoc32/include/"):]
				else:
					continue
				src = find_ci(d, parts[0])
				if src:
					link(src, dst.strip().lstrip("/"))

for r in REPOS:
	base = os.path.join(ref, r)
	for d, ds, fs in os.walk(base):
		if skipped(base, d):
			continue
		for f in fs:
			if f.lower().endswith(HDR):
				link(os.path.join(d, f), f)
print(n, "headers")
