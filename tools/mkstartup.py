#!/usr/bin/env python3
"""Builds the cfw's boot animation"""

import struct
import sys
from pathlib import Path

from PIL import Image

W, H = 640, 480
KFade = 8  # frames 0..KFade-1 fade in, the rest hold the logo


def frames(mbm):
	uid1, uid2, uid3, check, trailer = struct.unpack_from("<5I", mbm, 0)
	if (uid1, uid2) != (0x10000037, 0x10000042):
		raise SystemExit("not an mbm")
	n = struct.unpack_from("<I", mbm, trailer)[0]
	offs = struct.unpack_from("<%dI" % n, mbm, trailer + 4)
	out = []
	for o in offs:
		size, hl, w, h, tw, th, bpp, col, pal, comp = struct.unpack_from("<10I", mbm, o)
		if (w, h, bpp, col, pal, comp, hl) != (W, H, 16, 1, 0, 3, 40):
			raise SystemExit("unexpected frame at 0x%x" % o)
		out.append((bytearray(mbm[o:o + hl]), mbm[o + hl:o + size]))
	return out


def decode(data):
	out = bytearray()
	i = 0
	while i < len(data):
		c = data[i]
		i += 1
		if c < 128:
			out += data[i:i + 2] * (c + 1)
			i += 2
		else:
			k = 256 - c
			out += data[i:i + 2 * k]
			i += 2 * k
	return bytes(out)


def encode(px):
	pix = [px[i:i + 2] for i in range(0, len(px), 2)]
	out = bytearray()
	i, n = 0, len(pix)
	while i < n:
		run = 1
		while i + run < n and run < 128 and pix[i + run] == pix[i]:
			run += 1
		if run >= 2:
			out.append(run - 1)
			out += pix[i]
			i += run
			continue
		# literals up to the next pair of equal pixels
		j = i
		while j < n and j - i < 128 and not (j + 1 < n and pix[j + 1] == pix[j]):
			j += 1
		if j == i:
			j = i + 1
		out.append(256 - (j - i))
		for p in pix[i:j]:
			out += p
		i = j
	return bytes(out)


def to565(im):
	im = im.convert("RGB")
	out = bytearray()
	for r, g, b in im.getdata():
		v = (r >> 3) << 11 | (g >> 2) << 5 | (b >> 3)
		out += struct.pack("<H", v)
	return bytes(out)


def main():
	base_path, logo_path, out_path = sys.argv[1:4]
	preview = sys.argv[4] if len(sys.argv) > 4 else None
	if base_path.endswith(".fpsx"):
		sys.path.insert(0, str(Path(__file__).resolve().parent))
		import fpsxtool, fpsx, rofs  # noqa: E401
		image, _ = fpsxtool.extract(fpsx.Fpsx.read(Path(base_path)))
		base = rofs.find(rofs.open_rofs(image), "/resource/apps/Startup.mbm")["data"]
	else:
		base = open(base_path, "rb").read()
	fr = frames(base)

	# the encoder against nokia's own frames
	for k, (_, data) in enumerate(fr):
		px = decode(data)
		if len(px) != W * H * 2:
			raise SystemExit("base frame %d decodes to %d bytes" % (k, len(px)))
		if decode(encode(px)) != px:
			raise SystemExit("encoder fails on base frame %d" % k)

	logo = Image.open(logo_path).convert("RGB")
	if logo.size != (W, H):
		raise SystemExit("logo must be %dx%d" % (W, H))
	black = Image.new("RGB", (W, H))
	body = bytearray()
	offs = []
	last = None
	for k, (hdr, _) in enumerate(fr):
		a = min(1.0, (k + 1) / KFade)
		im = Image.blend(black, logo, a)
		last = im
		px = to565(im)
		data = encode(px)
		if decode(data) != px:
			raise SystemExit("frame %d doesn't round trip" % k)
		struct.pack_into("<I", hdr, 0, len(hdr) + len(data))
		offs.append(20 + len(body))
		body += hdr + data
	trailer = 20 + len(body)
	out = bytearray(base[:16]) + struct.pack("<I", trailer) + body
	out += struct.pack("<I", len(offs)) + b"".join(struct.pack("<I", o) for o in offs)

	# read it back the way the base was read
	back = frames(bytes(out))
	if len(back) != len(fr):
		raise SystemExit("frame count changed")
	open(out_path, "wb").write(out)
	if preview:
		last.save(preview)
	print("%s: %d frames, %d bytes (base %d)" % (out_path, len(back), len(out), len(base)))


if __name__ == "__main__":
	main()
