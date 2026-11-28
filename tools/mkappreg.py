# python2 (ensymble's resource writer): the app registration (_reg.rsc) and
# the caption resource (_loc.rsc) for a native exe, the layout of
# e6-linux/tools/mkreg.py, with any caption length and a language neutral
# .rsc (the rom has no .rNN for it)
#   python2 mkappreg.py ENSYMBLE_DIR UID3HEX EXENAME CAPTION OUTDIR
import os
import sys

ens, uid3, exename, caption, outdir = sys.argv[1:6]
sys.path.insert(0, os.path.join(ens, "ensymble"))
from utils import rscfile

uid3 = int(uid3, 16)
caption = caption.decode("utf-8")
locbase = u"\\resource\\apps\\%s_loc" % exename
rw = rscfile.RSCWriter(uid2=0x101f8021, uid3=uid3)
rw.addresource(rscfile.Resource(["LONG", "LLINK", "LTEXT", "LONG", "LTEXT", "LONG", "BYTE", "BYTE",
	"BYTE", "BYTE", "LTEXT", "BYTE", "WORD", "WORD", "WORD", "LLINK"],
	0, 0, exename, 0, locbase, 1, 0, 0, 0, 0, "", 0, 0, 0, 0, 0))
open(os.path.join(outdir, "%s_reg.rsc" % exename), "wb").write(rw.tostring())
rw = rscfile.RSCWriter(uid2=0, offset="    ")
rw.addresource(rscfile.Resource(["LONG", "LLINK", "LTEXT", "LONG", "LLINK", "LTEXT", "WORD", "LTEXT",
	"WORD", "LTEXT"], 0, 0, caption, 0, 0, caption, 0, "", 0, ""))
open(os.path.join(outdir, "%s_loc.rsc" % exename), "wb").write(rw.tostring())
