#!/usr/bin/env python3
import argparse
import hashlib
import json
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "boot-unlock/tools"))
import crc32_patch # noqa: E402
import fpsx # noqa: E402

PART_END = 0x10680000


def data_records(f):
	recs = sorted((r for r in f.records if r.kind == 0x17), key=lambda r: r.address)
	for a, b in zip(recs, recs[1:]):
		if b.address != a.address + len(a.payload):
			raise SystemExit("base 0x17 records are not contiguous")
	return recs


def extract(base):
	recs = data_records(base)
	blob = b"".join(bytes(r.payload) for r in recs)
	pad = len(blob) - len(blob.lstrip(b"\0"))
	if blob[pad:pad + 3] != b"ROF":
		raise SystemExit("data does not start with a ROFS header")
	return blob[pad:], recs[0].address + pad


def pack(base_path, image, out_path):
	raw = base_path.read_bytes()
	base = fpsx.Fpsx.read(base_path)
	recs = data_records(base)
	first, chunk = recs[0].address, len(recs[0].payload)
	tmpl = recs[0]
	_, rofs_at = extract(base)
	image = bytes(rofs_at - first) + image
	if first + len(image) > PART_END:
		raise SystemExit("image does not fit the ROFS2 partition")
	padded = image + b"\xff" * ((-len(image)) % chunk)
	new = []
	for off in range(0, len(padded), chunk):
		h = bytearray(tmpl.header)
		struct.pack_into(">II", h, tmpl.location, chunk, first + off)
		r = fpsx.Record(0, tmpl.marker, tmpl.subblock_count, 0x17, tmpl.header_size, h, 0,
		                bytearray(padded[off:off + chunk]), 0)
		r.refresh_checksums()
		new.append(r)
	meta = [r for r in base.records if r.kind != 0x17]
	if base.records[:len(meta)] != meta:
		raise SystemExit("unexpected record order in base")
	out = bytearray(raw[:base.body_offset])
	for r in meta + new:
		out += r.to_bytes()
	out += base.trailing
	target = zlib.crc32(raw) & 0xffffffff
	crc32_patch.patch(out, target, 17)
	if zlib.crc32(bytes(out)) & 0xffffffff != target:
		raise SystemExit("CRC compensation failed")
	out_path.write_bytes(out)
	check = fpsx.Fpsx.read(out_path)
	check.verify()
	blob, addr = extract(check)
	if addr != rofs_at or blob[:len(image) - (rofs_at - first)] != image[rofs_at - first:]:
		raise SystemExit("round trip mismatch")
	return {"out": str(out_path), "size": len(out), "crc32": "0x%08x" % target,
	        "sha256": hashlib.sha256(out).hexdigest(), "records": len(new),
	        "image_size": len(image), "end": "0x%x" % (first + len(padded))}


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("mode", choices=["extract", "pack"])
	ap.add_argument("base", type=Path)
	ap.add_argument("args", nargs="+", type=Path)
	ap.add_argument("--report", type=Path)
	a = ap.parse_args()
	if a.mode == "extract":
		blob, addr = extract(fpsx.Fpsx.read(a.base))
		a.args[0].write_bytes(blob)
		print("0x%x bytes at 0x%x" % (len(blob), addr))
	else:
		rep = pack(a.base, a.args[0].read_bytes(), a.args[1])
		print(json.dumps(rep, indent=1))
		if a.report:
			a.report.write_text(json.dumps(rep, indent=1) + "\n")


if __name__ == "__main__":
	main()
