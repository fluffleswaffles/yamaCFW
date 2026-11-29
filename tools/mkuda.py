#!/usr/bin/env python3
"""builds the cfw's UDA without dead preinstalled packages"""

import re
import struct
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
CFW = HERE.parent
sys.path.insert(0, str(HERE))
import fpsxtool  # noqa: E402  (puts boot-unlock/tools on the path)
import crc32_patch  # noqa: E402
import fpsx  # noqa: E402

BASE = CFW.parents[1] / "firmware/cfw-rm609/RM-609/RM-609_111.140.0058_U13.01_79.uda.fpsx"
REG = "/sys/install/sisregistry"

REMOVE = {
	# microsoft
	0x200430d7: "Microsoft Apps", 0x20043643: "Microsoft Lync",
	0x2003ddc3: "Microsoft Configure Applications", 0x2002defd: "ExtendedPresenter",
	0x20043f8b: "Microsoft Shared",
	# nokia store
	0x2002d07f: "ovistore", 0x20038b9e: "ovistoreNFCplugin", 0x200261c9: "storeinstaller",
	0x200261c5: "nokiastoreclient", 0x20029b7b: "Qt AdConnector",
	# social
	0x200269a4: "Social Home Screen Widget", 0x2002699f: "Social Installer P",
	0x200261c4: "symbiansoloplugin",
	# dead services
	0x101ffb51: "Ovi Music", 0x2003a93f: "Guides", 0x20029b71: "Weather",
	0x20029b57: "SyncShareV2Quick",
	# maps, drive, places
	0x2003fd1a: "Places nearby", 0x20029b69: "Drive", 0x20029b67: "Map Apps",
	0x20001f63: "Nokia Maps", 0x20029b6a: "Nokia Maps", 0x20029b70: "Headless Map and Navigation",
	0x20029b62: "Maps Settings Plugin", 0x2003fd1c: "MapsPlugin", 0x200261cd: "MapService",
	0x20029c47: "Nokia Maps ODML", 0x20029b6c: "Nokia Maps Engine",
	0x2003fd5f: "declarative_places_ui1", 0x2003fd5e: "declarative_places1",
	0x2003fd5d: "qtplaces1", 0x10005234: "Maps IAD User Guide",
}


WIDGETS = {"com.nokia.socialmixer.v1": 0x2000dbbc}  # Social
WIDGET_DIR = "/private/10282822"
WIDGET_REG = "/private/10282f06/preinstalled_widgetentrystore.xml"
NONNATIVE = "/private/10003a3f/import/apps/nonnative/resource"


def fat_image(f):
	recs = sorted(f.data_records(), key=lambda r: r.address)
	first = recs[0].address
	end = recs[-1].address + len(recs[-1].payload)
	return bytearray(f.read_section(first, end - first)), first


def full(image):
	sectors = struct.unpack_from("<I", image, 32)[0]
	return image + bytes(sectors * 512 - len(image))


def mt(img, *args, check=True):
	args = [re.sub(r"([*?\[\]])", r"\\\1", a) if a.startswith("::") and a != "::/*" else a for a in args]
	return subprocess.run([args[0], "-i", str(img)] + list(args[1:]),
	                      capture_output=True, text=True, check=check).stdout


def listing(img, dirs=False):
	out = {}
	for line in mt(img, "mdir", "-/", "-b", "::/").splitlines():
		if line.startswith("::/") and line.endswith("/") == dirs:
			out[line[2:].rstrip("/").lower()] = line[2:].rstrip("/")
	return out


def widget_registry(data):
	if data[:2] != b"\xff\xfe":
		raise SystemExit("widget registry isn't utf-16le")
	text = data[2:].decode("utf-16-le")
	entries = re.findall(r"<entry>.*?</entry>\n?", text, re.S)
	gone = [e for e in entries if any("<val>%s<" % w in e for w in WIDGETS)]
	if len(gone) != len(WIDGETS):
		raise SystemExit("widget registry: %d of %d widgets found" % (len(gone), len(WIDGETS)))
	for e in gone:
		text = text.replace(e, "")
	# same size as before, so it's rewritten in its own clusters: whitespace
	# inside the root element, which xml ignores
	pad = (len(data) - 2) // 2 - len(text)
	text = text.replace("</widgetregistry>", " " * pad + "</widgetregistry>")
	out = b"\xff\xfe" + text.encode("utf-16-le")
	if len(out) != len(data):
		raise SystemExit("widget registry size")
	return out


def reg_paths(data):
	out = set()
	for m in re.finditer(rb"[a-zA-Z]:\\", data):
		p = m.start()
		n = None
		if p >= 1 and data[p - 1] & 3 == 0:
			n = data[p - 1] >> 2
		if p >= 2 and n is None or (p >= 2 and n is not None and p + n > len(data)):
			v = struct.unpack_from("<H", data, p - 2)[0]
			n = v >> 3 if v & 3 == 1 else None
		if n and p + n <= len(data):
			text = data[p:p + n]
			if all(0x20 <= c < 0x7f for c in text):
				out.add(text.decode("ascii"))
	return out


def owned(img, uid, files):
	targets = set()
	for path in files:
		if not path.startswith("%s/%08x/" % (REG, uid)):
			continue
		with tempfile.TemporaryDirectory() as t:
			out = Path(t) / "c"
			mt(img, "mcopy", "-n", "::" + files[path], str(out))
			data = out.read_bytes()
		if path.endswith(".ctl"):
			found = [m.group().decode("utf-16-le")
			         for m in re.finditer(rb"[!a-zA-Z]\x00:\x00\\\x00(?:[ -~]\x00)+", data)]
		elif path.endswith(".reg"):
			found = reg_paths(data)
		else:
			continue
		for p in found:
			if p[0] in "!cC":
				targets.add(p[2:].replace("\\", "/").lower())
	return {p for p in targets if p in files}


def clusters(img, path):
	out = set()
	for a, b in re.findall(r"<(\d+)(?:-(\d+))?>", mt(img, "mshowfat", "::" + path)):
		out.update(range(int(a), int(b or a) + 1))
	return out


def fats(image):
	reserved, nfats = struct.unpack_from("<HB", image, 14)
	size = struct.unpack_from("<I", image, 36)[0] * 512
	out = []
	for i in range(nfats):
		at = reserved * 512 + i * size
		out.append([e & 0x0fffffff for e in struct.unpack_from("<%dI" % (size // 4), image, at)])
	return out


def tree(image, where):
	img = Path(where) / "img"
	img.write_bytes(full(image))
	d = Path(where) / "tree"
	d.mkdir()
	mt(img, "mcopy", "-s", "-n", "-p", "::/*", str(d))
	return {str(p.relative_to(d)).lower(): p.read_bytes() for p in d.rglob("*") if p.is_file()}


def main():
	args = sys.argv[1:]
	src = BASE
	if args[:1] == ["--base"]:
		src, args = Path(args[1]), args[2:]
	out = Path(args[0]) if args else CFW / "out/uda-e6cfw.fpsx"
	raw = src.read_bytes()
	base = fpsx.Fpsx.read(src)
	image, first = fat_image(base)

	with tempfile.TemporaryDirectory() as t:
		img = Path(t) / "uda.img"
		img.write_bytes(full(image))
		files = listing(img)
		uids = sorted({int(p.split("/")[4], 16) for p in files
		               if p.startswith(REG + "/") and re.match(r"[0-9a-f]{8}$", p.split("/")[4])})
		missing = set(REMOVE) - set(uids)
		if missing:
			raise SystemExit("%d of the %d packages to remove aren't installed in the base: %s"
			                 % (len(missing), len(REMOVE), ["%08x" % u for u in sorted(missing)]))
		own = {u: owned(img, u, files) for u in uids}
		keep = set().union(*(own[u] for u in uids if u not in REMOVE))
		doomed, shared = set(), set()
		for u in REMOVE:
			doomed |= own[u] - keep
			shared |= own[u] & keep
			doomed |= {p for p in files if p.startswith("%s/%08x/" % (REG, u))}
		freed = set()
		for p in doomed:
			freed |= clusters(img, files[p])
		for u in REMOVE:
			freed |= clusters(img, "%s/%08x" % (REG, u))
		folders = listing(img, dirs=True)
		gone_dirs = []
		for w, wuid in WIDGETS.items():
			top = "%s/%s" % (WIDGET_DIR, w)
			doomed |= {p for p in files if p.startswith(top + "/")}
			doomed |= {p for p in files if p.startswith("%s/%08x_" % (NONNATIVE, wuid))}
			gone_dirs += sorted((d for d in folders if d == top or d.startswith(top + "/")),
			                    key=len, reverse=True)
		gone_dirs += ["%s/%08x" % (REG, u) for u in REMOVE]
		for d in gone_dirs:
			freed |= clusters(img, folders[d])
		for p in doomed:
			freed |= clusters(img, files[p])
		for p in sorted(doomed):
			mt(img, "mdel", "::" + files[p])
		for d in gone_dirs:  # deepest first
			mt(img, "mrd", "::" + folders[d])
		with tempfile.TemporaryDirectory() as t2:
			reg_in = Path(t2) / "in"
			mt(img, "mcopy", "-n", "::" + files[WIDGET_REG], str(reg_in))
			old = reg_in.read_bytes()
		new = widget_registry(old)
		chain = []
		for a, b in re.findall(r"<(\d+)(?:-(\d+))?>", mt(img, "mshowfat", "::" + files[WIDGET_REG])):
			chain.extend(range(int(a), int(b or a) + 1))
		whole = bytearray(img.read_bytes())
		csize = struct.unpack_from("<B", whole, 13)[0] * 512
		reserved, nfats = struct.unpack_from("<HB", whole, 14)
		data_at = (reserved + nfats * struct.unpack_from("<I", whole, 36)[0]) * 512
		for i in range(0, len(new), csize):
			at = data_at + (chain[i // csize] - 2) * csize
			if bytes(whole[at:at + len(old[i:i + csize])]) != old[i:i + csize]:
				raise SystemExit("widget registry clusters don't hold the file")
			whole[at:at + len(new[i:i + csize])] = new[i:i + csize]
		img.write_bytes(whole)
		allocated = set()
		whole = img.read_bytes()
		new_image = bytearray(whole[:len(image)])
		reserved, nfats = struct.unpack_from("<HB", image, 14)
		size = struct.unpack_from("<I", image, 36)[0] * 512
		for i in range(1, nfats):
			at = reserved * 512 + i * size
			new_image[at:at + size] = image[at:at + size]
		after = listing(img)
		if any(whole[len(image):]):
			raise SystemExit("mtools wrote past the flashed part of the filesystem")

	if set(after) != set(files) - doomed:
		raise SystemExit("the file set isn't base minus the removed packages: %s"
		                 % sorted(set(after) ^ (set(files) - doomed))[:5])
	if len(new_image) != len(image):
		raise SystemExit("image size changed")
	old_fats, new_fats = fats(image), fats(new_image)
	if old_fats[1:] != new_fats[1:]:
		raise SystemExit("a second FAT changed")
	for i, (old, new) in enumerate(zip(old_fats[:1], new_fats[:1])):
		for c, (a, b) in enumerate(zip(old, new)):
			if a != b and not (c in freed and b == 0) and c not in allocated:
				raise SystemExit("FAT %d entry %d changed %x -> %x, not a freed cluster" % (i, c, a, b))
	with tempfile.TemporaryDirectory() as t1, tempfile.TemporaryDirectory() as t2:
		before, now = tree(image, t1), tree(new_image, t2)
	if set(now) != set(before) - doomed and set(now) != {p for p in before if p not in {d.lstrip("/") for d in doomed}}:
		raise SystemExit("extracted file set isn't base minus the removed files")
	changed = [p for p in now if now[p] != before[p]]
	if changed != [WIDGET_REG.lstrip("/")]:
		raise SystemExit("remaining files changed: %s" % changed[:5])

	covered = bytearray(len(image))
	for r in base.data_records():
		o = r.address - first
		covered[o:o + len(r.payload)] = b"\1" * len(r.payload)
		if new_image[o:o + len(r.payload)] != r.payload:
			r.payload[:] = new_image[o:o + len(r.payload)]
			r.refresh_checksums()
	stray = [i for i in range(len(image)) if image[i] != new_image[i] and not covered[i]]
	if stray:
		raise SystemExit("mtools wrote outside the flashed records: 0x%x" % stray[0])
	body = bytearray(raw[:base.body_offset])
	for r in base.records:
		body += r.to_bytes()
	body += base.trailing
	if len(body) != len(raw):
		raise SystemExit("size changed")
	target = zlib.crc32(raw) & 0xffffffff
	crc32_patch.patch(body, target, 17)
	if zlib.crc32(bytes(body)) & 0xffffffff != target:
		raise SystemExit("CRC compensation failed")
	out.parent.mkdir(parents=True, exist_ok=True)
	out.write_bytes(body)
	back = fpsx.Fpsx.read(out)
	back.verify()
	if fat_image(back)[0] != new_image:
		raise SystemExit("the fpsx doesn't read back as the new filesystem")

	for u in sorted(REMOVE):
		print("  - %08x %-36s %4d files" % (u, REMOVE[u], len(own[u] - keep) ))
	if shared:
		print("  kept, another package lists them too: %d files" % len(shared))
	print("  - widget %s: bundle, registration, registry entry" % ", ".join(WIDGETS))
	print("%s: %d packages + %d widget, %d files removed, %d bytes, crc %08x"
	      % (out, len(REMOVE), len(WIDGETS), len(doomed), len(body), target))


if __name__ == "__main__":
	main()
