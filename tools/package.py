#!/usr/bin/env python3
"""packages the cfw as a complete flash set"""

import argparse
import hashlib
import os
import re
import shutil
import subprocess
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import cfwmod  # noqa: E402

CFW = HERE.parent
BASE_DIR = CFW.parents[1] / "firmware/cfw-rm609/RM-609"
OUT = CFW / "out"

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
- the linux loader (e6bfix) updates over the air too: from manifest.2, through
  e6bfixup into C:\\sys\\bin, where e6boot looks before the rom's copy
- menu buttons: words don't break any more ("Symbia/n")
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


def one(base_dir, suffix, required=True):
	hits = sorted(f for f in base_dir.iterdir() if f.is_file() and f.name.lower().endswith(suffix))
	if len(hits) > 1 or (required and not hits):
		raise SystemExit("%s: expected one *%s, found %d" % (base_dir, suffix, len(hits)))
	return hits[0] if hits else None


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("name", nargs="?", help="default: the next free e6cfw-N (needed with --base-dir)")
	ap.add_argument("--base-dir", type=Path, help="someone's own RM-609 flash set to put the cfw on")
	ap.add_argument("--module", type=Path, help="an exported module instead of build/")
	ap.add_argument("--version", help="the cfw number, default: N from e6cfw-N")
	ap.add_argument("--keep", action="append", default=[], help="see mkrofs2.py")
	a = ap.parse_args()
	base_dir = a.base_dir or BASE_DIR
	own = a.base_dir is not None
	if a.name:
		name = a.name
	elif own:
		raise SystemExit("name the set when it's built on your own firmware")
	else:
		n = 1
		while (OUT / ("e6cfw-%d" % n)).exists():
			n += 1
		name = "e6cfw-%d" % n
	dest = OUT / name / "RM-609"
	if dest.parent.exists():
		raise SystemExit("already there: %s" % dest.parent)
	num = re.fullmatch(r"e6cfw-(\d+)", name)
	version = a.version or (num.group(1) if num else "0")

	core = one(base_dir, ".core.fpsx")
	have = cfwmod.core_version(core)
	if have != cfwmod.CORE:
		raise SystemExit("%s: core %s, the cfw needs %s (e6bfix.ldd is built for that kernel)"
		                 % (core.name, have or "unknown", cfwmod.CORE))
	rofs2_base, uda_base = one(base_dir, ".rofs2.fpsx"), one(base_dir, ".uda.fpsx", required=False)

	rofs2 = OUT / "rofs2-e6cfw.fpsx"
	cmd = [sys.executable, str(HERE / "mkrofs2.py"), "--base", str(rofs2_base), str(rofs2), version]
	if a.module:
		cmd += ["--module", str(a.module)]
	for k in a.keep:
		cmd += ["--keep", k]
	subprocess.run(cmd, check=True)
	uda, uda_note = None, "no uda in the base"
	if uda_base:
		uda = OUT / "uda-e6cfw.fpsx"
		r = subprocess.run([sys.executable, str(HERE / "mkuda.py"), "--base", str(uda_base), str(uda)],
		                   capture_output=True, text=True)
		print(r.stdout, end="")
		if r.returncode == 0:
			uda_note = "the uda is slimmed (tools/mkuda.py)"
		elif own:
			# someone else's C: content: theirs as it was, not half slimmed
			uda = None
			why = r.stderr.strip().splitlines()[-1].split(": [")[0]
			uda_note = "the uda is the base's own, not slimmed (%s)" % why
			print(uda_note)
		else:
			raise SystemExit(r.stderr)

	dest.mkdir(parents=True)
	for f in sorted(base_dir.iterdir()):
		if not f.is_file():
			continue
		target = dest / f.name
		if f == rofs2_base or (f == uda_base and uda):
			shutil.copyfile(rofs2 if f == rofs2_base else uda, target)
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
	if rofs2_base.name not in names:
		raise SystemExit("the vpl doesn't list the rofs2")
	absent, checked = [], 0
	for fname, want in listed:
		p = dest / fname
		if not p.is_file():
			if (base_dir / fname).exists():
				raise SystemExit("not copied: " + fname)
			absent.append(fname)
			continue
		if want is not None:
			if crc(p) != want:
				raise SystemExit("crc mismatch: %s (vpl %08x)" % (fname, want))
			checked += 1
	for n in [rofs2_base.name] + ([uda_base.name] if uda else []):
		if crc(dest / n) != dict(listed)[n]:
			raise SystemExit("the cfw's %s doesn't carry the vpl's crc" % n)

	(dest.parent / "CFW.txt").write_text(
		"%s: flash the RM-609 folder with yamaflash\n"
		"  with the UDA: a clean install, wipes C:\n"
		"  without it:   an update, C: (apps, settings, messages) stays\n"
		"base: %s, core %s; only the rofs2%s\n"
		"%s\n\n%s"
		% (name, base_dir if own else "firmware/cfw-rm609/RM-609", have,
		   " and the uda differ" if uda else " differs", uda_note, CHANGES))
	sums = ["%s  RM-609/%s" % (sha256(f), f.name) for f in sorted(dest.iterdir())]
	(dest.parent / "SHA256SUMS").write_text("\n".join(sums) + "\n")
	print("%s: %d files, %d crcs checked against the vpl" % (dest.parent, len(sums), checked))
	for fname in absent:
		print("  not in the base either (not flashed): " + fname)


if __name__ == "__main__":
	main()
