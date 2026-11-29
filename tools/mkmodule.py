#!/usr/bin/env python3
"""exports the cfw as a module, for people cooking it into their own firmware
   mkmodule.py VERSION [DEST]   -> out/e6cfw-module-VERSION/ and its .zip"""

import shutil
import sys
from pathlib import Path

import cfwmod

README = """\
e6cfw module %(version)s, for the Nokia E6 (RM-609) core %(core)s only

files/ holds the cfw's files under their ROFS2 paths. Add them to your own
ROFS2 (Nokia Cooker or similar) and keep everything else as it is: your core,
ROFS1, ROFS3, keyboard layout and languages aren't touched by the cfw.

module.txt lists every file with its sha256:
  add      a file your ROFS2 doesn't have yet
  replace  a file your ROFS2 has; "splash" marks the boot animation, which you
           may leave out to keep your own

e6bfix.ldd (the Linux handoff) is built against the %(core)s kernel. On any
other core version it will not work, so don't cook it onto one.

The e6cfw tools can do the same without a cooker:
  tools/mkrofs2.py --base YOUR.rofs2.fpsx --module THIS_FOLDER OUT.fpsx
"""


def main():
	if len(sys.argv) < 2:
		raise SystemExit(__doc__)
	version = sys.argv[1]
	dest = Path(sys.argv[2]) if len(sys.argv) > 2 else cfwmod.CFW / ("out/e6cfw-module-%s" % version)
	mod = cfwmod.built(version)
	cfwmod.export(mod, dest)
	(dest / "README.txt").write_text(README % mod)
	if cfwmod.load(dest) != {k: mod[k] for k in ("version", "core", "add", "replace")}:
		raise SystemExit("the module doesn't read back as built")
	z = shutil.make_archive(str(dest), "zip", dest.parent, dest.name)
	print("%s: %d added, %d replaced; %s" % (dest, len(mod["add"]), len(mod["replace"]), z))


if __name__ == "__main__":
	main()
