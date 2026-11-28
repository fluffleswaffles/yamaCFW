#!/usr/bin/env python3
"""packages the cfw as a complete flash set"""

import hashlib
import os
import re
import shutil
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
CFW = HERE.parent
BASE_DIR = CFW.parents[1] / "firmware/cfw-rm609/RM-609"
OUT = CFW / "out"
ROFS2_NAME = "RM-609_111.140.0058_43.01_Americas_QW3_79_prd.rofs2.fpsx"
UDA_NAME = "RM-609_111.140.0058_U13.01_79.uda.fpsx"

CHANGES = """\
- boot menu before the desktop: Linux / Symbian, 5 s, then Symbian
  (E:\\bootmenu.off or C:\\bootmenu.off turns it off; a boot that didn't get
  out of the menu skips it once, never for good)
- Linux: e6bfix takes its 32 mb at the menu and holds, Symbian boots on behind
  "Starting Linux...", the jump comes at 3.5G (with SIM) or after 3 s (no SIM).
  any key but OK in that time = Symbian. C: and E: are committed to flash
  before the jump (lost writes turned the menu off in e6cfw-3)
- boot animation: the rapuyama-linux logo fades in instead of the Nokia hands
- slim: Office/Lync, the Nokia Store, Social, Ovi Music, Guides, Weather, Sync,
  Maps/Drive/Places aren't in the uda any more (tools/mkuda.py)
- "Linux update": downloads a signed Image + e6.dtb over plain http from the
  server in E:\\e6ota.url and installs it. an update linux's e6-update staged on
  the memory card is installed before the menu (ota/README.md)
"""


def crc(path):
	c = 0
	with open(path, "rb") as f:
		for block in iter(lambda: f.read(1 << 20), b""):
			c = zlib.crc32(block, c)
	return c & 0xffffffff


def sha256(path):
	h = hashlib.sha256()
	with open(path, "rb") as f:
		for block in iter(lambda: f.read(1 << 20), b""):
			h.update(block)
	return h.hexdigest()


def vpl_files(vpl):
	text = vpl.read_text(errors="replace")
	out = []
	for block in re.findall(r"<File>(.*?)</File>", text, re.S):
		name = re.search(r"<Name>(.*?)</Name>", block)
		c = re.search(r"<Crc>([0-9a-fA-F]+)</Crc>", block)
		check = re.search(r"<EnableCRCVerification>true</EnableCRCVerification>", block)
		if name:
			out.append((name.group(1), int(c.group(1), 16) if c and check else None))
	return out


def main():
	if len(sys.argv) > 1:
		name = sys.argv[1]
	else:
		n = 1
		while (OUT / ("e6cfw-%d" % n)).exists():
			n += 1
		name = "e6cfw-%d" % n
	dest = OUT / name / "RM-609"
	if dest.parent.exists():
		raise SystemExit("already there: %s" % dest.parent)

	rofs2 = OUT / "rofs2-e6cfw.fpsx"
	num = re.fullmatch(r"e6cfw-(\d+)", name)
	subprocess.run([sys.executable, str(HERE / "mkrofs2.py"), str(rofs2), num.group(1) if num else "0"], check=True)
	uda = OUT / "uda-e6cfw.fpsx"
	subprocess.run([sys.executable, str(HERE / "mkuda.py"), str(uda)], check=True)

	dest.mkdir(parents=True)
	for f in sorted(BASE_DIR.iterdir()):
		if not f.is_file():
			continue
		target = dest / f.name
		if f.name in (ROFS2_NAME, UDA_NAME):
			shutil.copyfile(rofs2 if f.name == ROFS2_NAME else uda, target)
			continue
		try:
			os.link(f, target)
		except OSError:
			shutil.copyfile(f, target)

	vpls = list(dest.glob("*.vpl"))
	if len(vpls) != 1:
		raise SystemExit("expected one vpl, found %d" % len(vpls))
	listed = vpl_files(vpls[0])
	names = {n for n, _ in listed}
	if ROFS2_NAME not in names:
		raise SystemExit("the vpl doesn't list the rofs2")
	absent, checked = [], 0
	for fname, want in listed:
		p = dest / fname
		if not p.is_file():
			if (BASE_DIR / fname).exists():
				raise SystemExit("not copied: " + fname)
			absent.append(fname)
			continue
		if want is not None:
			if crc(p) != want:
				raise SystemExit("crc mismatch: %s (vpl %08x)" % (fname, want))
			checked += 1
	for n in (ROFS2_NAME, UDA_NAME):
		if crc(dest / n) != dict(listed)[n]:
			raise SystemExit("the cfw's %s doesn't carry the vpl's crc" % n)

	(dest.parent / "CFW.txt").write_text(
		"%s: flash the RM-609 folder with yamaflash, UDA included (wipes C:)\n"
		"base: firmware/cfw-rm609/RM-609, only the rofs2 and the uda differ\n\n%s"
		% (name, CHANGES))
	sums = ["%s  RM-609/%s" % (sha256(f), f.name) for f in sorted(dest.iterdir())]
	(dest.parent / "SHA256SUMS").write_text("\n".join(sums) + "\n")
	print("%s: %d files, %d crcs checked against the vpl" % (dest.parent, len(sums), checked))
	for fname in absent:
		print("  not in the base either (not flashed): " + fname)


if __name__ == "__main__":
	main()
