#!/usr/bin/env python3
"""decode/build SSM static command list resource files (.rsc)"""

import struct
import sys

CMD = {1: "StartProcess", 2: "StartApp", 3: "WaitForApparcInit", 4: "MultipleWait",
       5: "AMAStarter", 6: "PublishSystemState", 7: "PublishSwp", 8: "CreateSwp",
       9: "ReqSwProperty", 10: "LoadSup", 11: "PowerOff", 12: "FinaliseDrives",
       13: "PersistHal", 14: "LoadDLL", 15: "CustomCommand", 16: "SetPAndSKey"}
BEHAV = {1: "fire&forget", 2: "wait", 3: "deferred"}
UID1, UID2 = 0x101f4a6b, 0x2000d764


def runs(raw):
	out = bytearray()
	at = 0
	unicode_run = True
	while at < len(raw):
		n = raw[at]
		at += 1
		if n & 0x80:
			n = ((n & 0x7f) << 8) | raw[at]
			at += 1
		chunk = raw[at:at + n]
		at += n
		if unicode_run:
			if any(not 32 <= c < 127 for c in chunk):
				raise ValueError("non-ASCII SCSU run")
			if chunk and len(out) % 2:
				out.append(0xab)
			out += chunk.decode("ascii").encode("utf-16-le")
		else:
			out += chunk
		unicode_run = not unicode_run
	return bytes(out)


def read_resources(data):
	u1, u2, u3 = struct.unpack_from("<III", data)
	if (u1, u2) != (UID1, UID2) or data[16] != 1:
		raise ValueError("not a compressed-Unicode SSM command list")
	index = struct.unpack_from("<H", data, len(data) - 2)[0]
	n = (len(data) - index) // 2
	offs = struct.unpack_from("<%dH" % n, data, index)
	res = {}
	for i, (a, b) in enumerate(zip(offs, offs[1:]), 1):
		comp = bool(data[19 + (i - 1) // 8] & (1 << ((i - 1) % 8)))
		res[i] = runs(data[a:b]) if comp else data[a:b]
	return res


class Rd:
	def __init__(self, b):
		self.b, self.at = b, 0

	def u8(self):
		self.at += 1
		return self.b[self.at - 1]

	def u16(self):
		self.at += 2
		return struct.unpack_from("<H", self.b, self.at - 2)[0]

	def u32(self):
		self.at += 4
		return struct.unpack_from("<I", self.b, self.at - 4)[0]

	def ltext(self):
		n = self.u8()
		if n and self.at % 2:
			assert self.b[self.at] == 0xab, "LTEXT alignment"
			self.at += 1
		s = self.b[self.at:self.at + 2 * n].decode("utf-16-le")
		self.at += 2 * n
		return s


def command(res, rid):
	r = Rd(res[rid])
	c = {"res": rid, "cond": r.u32(), "type": CMD.get(r.u16(), "?")}
	c["version"] = r.u16()
	t = c["type"]
	if t in ("StartProcess", "StartApp"):
		c["severity"] = r.u16()
		c["name"] = r.ltext()
		c["args"] = r.ltext()
		c["behaviour"] = BEHAV.get(r.u8())
		c["timeout"] = r.u32()
		c["retries"] = r.u16()
		if t == "StartApp":
			c["viewless"], c["background"] = r.u8(), r.u8()
		c["monitor"] = r.u32()
		if c["version"] > 1:
			c["priority"] = r.u16()
	elif t == "CustomCommand":
		c["severity"] = r.u16()
		c["behaviour"] = BEHAV.get(r.u8())
		c["name"] = r.ltext()
		c["ordinal"] = r.u32()
		c["unload"] = r.u8()
		c["retries"] = r.u16()
		c["dll_data"] = r.u32()
		if c["version"] > 1:
			c["priority"] = r.u16()
	elif t == "PublishSystemState":
		c["severity"] = r.u16()
		c["behaviour"] = BEHAV.get(r.u8())
		r.u8()
		c["retries"] = r.u16()
		r.u8()
		if c["version"] > 1:
			c["priority"] = r.u16()
	elif t == "MultipleWait":
		c["timeout"] = r.u32()
		if c["version"] > 1:
			c["priority"] = r.u16()
	elif t in ("AMAStarter", "LoadSup", "PublishSwp", "SetPAndSKey", "ReqSwProperty",
	           "CreateSwp", "WaitForApparcInit"):
		c["severity"] = r.u16()
		c["raw"] = res[rid][r.at:].hex()
	c["_size"] = len(res[rid])
	return c


def dump(data):
	res = read_resources(data)
	r = Rd(res[1])
	version, _, mapping = r.u16(), r.u16(), r.u32()
	m = Rd(res[mapping])
	out = []
	for _ in range(m.u16()):
		lid, rid = m.u32(), m.u32()
		l = Rd(res[rid])
		delay = l.u32()
		cmds = [l.u32() for _ in range(l.u16())]
		out.append({"list": lid, "res": rid, "delay": delay,
		            "commands": [command(res, c) for c in cmds]})
	return out


if __name__ == "__main__":
	for p in sys.argv[2:]:
		print("==", p)
		for lst in dump(open(p, "rb").read()):
			print(" list 0x%x (res %d, delay %d)" % (lst["list"], lst["res"], lst["delay"]))
			for c in lst["commands"]:
				print("   %5s %-20s %-30s %s" % (hex(c.get("priority", 0)), c["type"], c.get("name", ""),
				      {k: v for k, v in c.items() if k not in ("priority", "type", "name", "res")}))

def uid_checksum(u1, u2, u3):
	def crc(data):
		c = 0
		for b in data:
			c ^= b << 8
			for _ in range(8):
				c = ((c << 1) ^ 0x1021) if c & 0x8000 else c << 1
				c &= 0xffff
		return c
	b = struct.pack("<III", u1, u2, u3)
	return crc(b[1::2]) << 16 | crc(b[0::2])


def _runlen(n):
	return bytes([n]) if n < 0x80 else bytes([0x80 | n >> 8, n & 0xff])


def encode(segments):
	out, plain = bytearray(), 0
	unicode_run = True
	has_text = any(isinstance(s, str) for s in segments)
	if not has_text:
		data = b"".join(segments)
		return data, len(data), False
	for s in segments:
		if isinstance(s, str):
			if not unicode_run:
				out += _runlen(0)
			if s and plain % 2:
				plain += 1
			out += _runlen(len(s)) + s.encode("ascii")
			plain += 2 * len(s)
			unicode_run = False
		else:
			if unicode_run:
				out += _runlen(0)
			out += _runlen(len(s)) + s
			plain += len(s)
			unicode_run = True
	return bytes(out), plain, True


def process_cmd(name, args="", severity=0, behaviour=2, timeout=0, retries=0, monitor=0, priority=0x7fff, cond=0):
	return [struct.pack("<IHHH", cond, 1, 2, severity) + bytes([len(name)]), name,
	        bytes([len(args)]), args,
	        struct.pack("<BIHIH", behaviour, timeout, retries, monitor, priority)]


def build(list_id, commands):
	res = [[struct.pack("<HHI", 1, 0, 2)],
	       [struct.pack("<HII", 1, list_id, 3)],
	       [struct.pack("<IH", 0, len(commands)) +
	        b"".join(struct.pack("<I", 4 + i) for i in range(len(commands)))]]
	res += commands
	enc = [encode(segs) for segs in res]
	bitmap = bytearray((len(enc) + 7) // 8)
	for i, (_, _, t) in enumerate(enc):
		if t:
			bitmap[i // 8] |= 1 << (i % 8)
	u = (UID1, UID2, 0)
	head = struct.pack("<IIII", *u, uid_checksum(*u)) + bytes([1]) + \
		struct.pack("<H", max(p for _, p, _ in enc)) + bytes(bitmap)
	body, offs = bytearray(head), []
	for c, _, _ in enc:
		offs.append(len(body))
		body += c
	offs.append(len(body))
	body += b"".join(struct.pack("<H", o) for o in offs)
	return bytes(body)
