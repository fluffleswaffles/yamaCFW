#!/usr/bin/env python3
"""puts the cfw onto a ROFS2: ours by default, or someone's own with --base
   mkrofs2.py [--base ROFS2.fpsx] [--module DIR] [--keep splash] [OUT] [VERSION]"""

import argparse
import hashlib
from pathlib import Path

import cfwmod
import fpsx
import fpsxtool

BASE = cfwmod.CFW.parents[1] / "firmware/cfw-rm609/RM-609/RM-609_111.140.0058_43.01_Americas_QW3_79_prd.rofs2.fpsx"


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("out", nargs="?", type=Path, default=cfwmod.CFW / "out/rofs2-e6cfw.fpsx")
	# the cfw's own number, e6ota tells people about a newer one
	ap.add_argument("version", nargs="?", default="0")
	ap.add_argument("--base", type=Path, default=BASE)
	ap.add_argument("--module", type=Path, help="an exported module instead of build/")
	ap.add_argument("--keep", action="append", default=[], choices=sorted(set(cfwmod.OPTIONAL.values())),
	                help="leave the base's own file in place")
	a = ap.parse_args()

	mod = cfwmod.load(a.module) if a.module else cfwmod.built(a.version)
	base_img, _ = fpsxtool.extract(fpsx.Fpsx.read(a.base))
	new_img, report = cfwmod.apply(base_img, mod, a.keep)

	a.out.parent.mkdir(parents=True, exist_ok=True)
	fpsxtool.pack(a.base, new_img, a.out)
	back, _ = fpsxtool.extract(fpsx.Fpsx.read(a.out))
	if back.rstrip(b"\xff") != new_img.rstrip(b"\xff"):
		raise SystemExit("packed fpsx doesn't hold the built image")
	print("\n".join(report))
	print("%s %d bytes sha1 %s" % (a.out, a.out.stat().st_size, hashlib.sha1(a.out.read_bytes()).hexdigest()))


if __name__ == "__main__":
	main()
