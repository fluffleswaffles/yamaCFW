"""Nokia ROFS/ROFx parser and builder"""

import struct

HEADER_SIZE, DIR_SIZE, ENTRY_SIZE = 48, 12, 30
METADATA_LIMIT = 32 * 1024 * 1024


class RofsError(ValueError):
	pass


def align(n):
	return n + ((4 - n) & 3)

def fold(name):
	return "".join(chr(ord(c) + 32) if "A" <= c <= "Z" else c for c in name)

def valid_name(name):
	return (name and len(name) <= 255 and name not in (".", "..")
	        and not any(c in '\\/:*?"<>|' or ord(c) < 0x20 for c in name))

def fail(msg):
	raise RofsError("ROFS: " + msg)

def _entries(b, start, end, directory, visit):
	at = start
	while at < end:
		if end - at < ENTRY_SIZE:
			fail("truncated entry")
		length = struct.unpack_from("<H", b, at)[0]
		name_at, attr, name_len = b[at + 18], b[at + 19], b[at + 29]
		used = name_at + name_len * 2
		if (name_at != ENTRY_SIZE or length < used or length > align(used) or used > end - at
		        or (length > end - at and used != end - at) or bool(attr & 0x10) != directory):
			fail("invalid %s entry at 0x%x" % ("directory" if directory else "file", at))
		name = b[at + name_at:at + used].decode("utf-16-le")
		if not valid_name(name):
			fail("invalid entry name")
		size, address = struct.unpack_from("<II", b, at + 20)
		visit({"name": name, "raw": bytearray(b[at:at + ENTRY_SIZE]), "size": size, "address": address})
		at += align(length)


def new_entry(name, directory):
	raw = bytearray(ENTRY_SIZE)
	raw[19] = 0x10 if directory else 1
	raw[28] = 0xff
	e = {"name": name, "raw": raw}
	if directory:
		e["children"] = {}
		e["padding"] = 0xff
	return e

def open_rofs(image):
	image = bytes(image)
	prefix = image[:HEADER_SIZE]
	typ = prefix[:4].decode("latin1")
	if len(prefix) != HEADER_SIZE or typ not in ("ROFS", "ROFx", "ROFX"):
		fail("unsupported image signature")
	start = prefix[4]
	root_address, tree_size, files_addr, files_size = struct.unpack_from("<IIII", prefix, 8)
	image_size, checksum, max_size = struct.unpack_from("<III", prefix, 36)
	adjustment = 0 if typ == "ROFS" else root_address - start
	tree_at = root_address - adjustment
	files_at = files_addr - adjustment
	if (struct.unpack_from("<H", prefix, 6)[0] != 0x200 or start < HEADER_SIZE or adjustment < 0
	        or tree_at != start or tree_size < DIR_SIZE + 4 or tree_at + tree_size > files_at
	        or files_at + files_size > image_size or image_size > len(image)
	        or tree_size + files_size > METADATA_LIMIT):
		fail("unsupported header or invalid section bounds")
	tree = image[tree_at:tree_at + tree_size]
	files = image[files_at:files_at + files_size]
	visited, dir_ranges, file_ranges = set(), [], []
	indexed = [0]

	def parse_dir(node, at, depth):
		if depth > 64 or at in visited or at < 0 or at + DIR_SIZE > tree_size:
			fail("invalid directory address")
		visited.add(at)
		size = struct.unpack_from("<H", tree, at)[0]
		first = tree[at + 3]
		sort_at = at + size
		if first < DIR_SIZE or size < first or sort_at + 4 > tree_size:
			fail("invalid directory size")
		dir_count, file_count = struct.unpack_from("<HH", tree, sort_at)
		end = at + align(size + align(4 + 2 * (dir_count + file_count)))
		if end > tree_size:
			fail("truncated directory index")
		dir_ranges.append((at, end))
		node["children"] = {}
		node["padding"] = tree[at + 2]

		def add(entry):
			key = fold(entry["name"])
			old = node["children"].get(key)
			if old is not None:
				if (entry.get("kind") == "hidden" and old.get("kind") == "hidden"
				        and entry["name"] == old["name"] and entry["raw"][2:] == old["raw"][2:]):
					old["copies"] = old.get("copies", 1) + 1
					return
				fail("duplicate entry name %s in %s" % (entry["name"], node.get("name", "/")))
			node["children"][key] = entry

		subdirs, local = [], []

		def visit_dir(e):
			add(e)
			subdirs.append(e)

		_entries(tree, at + first, sort_at, True, visit_dir)
		file_size = struct.unpack_from("<I", tree, at + 8)[0]
		if file_size:
			frm = struct.unpack_from("<I", tree, at + 4)[0] - adjustment - files_at
			indexed[0] += file_size
			if frm < 0 or frm + file_size > files_size or indexed[0] > files_size:
				fail("invalid file table address")
			file_ranges.append((frm, frm + file_size))

			def visit_file(e):
				address, size = e["address"], e["size"]
				offset = address - adjustment
				if address in (0, 0xffffffff):
					e["kind"] = "hidden"
				elif address < adjustment:
					e["kind"] = "reference"
				else:
					if offset < files_at + files_size or offset + size > image_size:
						fail("invalid file data address")
					e["data"] = image[offset:offset + size]
				add(e)
				local.append(e)

			_entries(files, frm, frm + file_size, False, visit_file)
		if len(subdirs) != dir_count or len(local) != file_count:
			fail("directory index count mismatch")
		for e in subdirs:
			parse_dir(e, e["address"] - adjustment - tree_at, depth + 1)

	root = {}
	parse_dir(root, 0, 0)
	for ranges in (dir_ranges, file_ranges):
		ranges.sort()
		for i in range(1, len(ranges)):
			if ranges[i][0] < ranges[i - 1][1]:
				fail("overlapping directory or file tables")
	return {"type": typ, "root": root, "header": bytearray(image[:start]),
	        "adjustment": adjustment, "image_size": image_size, "max_size": max_size}


def walk(node, prefix=""):
	for e in node["children"].values():
		path = prefix + "/" + e["name"]
		yield path, e
		if "children" in e:
			yield from walk(e, path)


def kind(e):
	if "children" in e:
		return "directory"
	return e.get("kind", "file")


def _parts(path):
	parts = path.replace("\\", "/").strip("/").split("/")
	if len(parts) > 65 or not all(valid_name(p) for p in parts):
		fail("invalid image path " + path)
	return parts


def find(tree, path):
	node = tree["root"]
	for p in _parts(path):
		node = node.get("children", {}).get(fold(p))
		if node is None:
			return None
	return node


def delete(tree, path):
	parts = _parts(path)
	name = parts.pop()
	d = tree["root"]
	for p in parts:
		d = (d or {}).get("children", {}).get(fold(p))
	if not d or fold(name) not in d.get("children", {}):
		fail("path not found " + path)
	del d["children"][fold(name)]


def _parent(tree, parts):
	d = tree["root"]
	for p in parts:
		k = fold(p)
		if k not in d["children"]:
			d["children"][k] = new_entry(p, True)
		d = d["children"][k]
		if "children" not in d:
			fail("a file already occupies a parent path")
	return d


def put(tree, path, data):
	parts = _parts(path)
	name = parts.pop()
	d = _parent(tree, parts)
	key = fold(name)
	old = d["children"].get(key)
	if old is not None and "children" in old:
		fail("a directory already occupies this path")
	e = old if old is not None else new_entry(name, False)
	# the first 16 bytes (the UIDs), short files padded with 0xff as Nokia's builder does
	e["raw"][2:18] = bytes(data[:16]).ljust(16, b"\xff")
	e["data"] = bytes(data)
	e.pop("kind", None)
	e.pop("copies", None)
	d["children"][key] = e
	return e


def hide(tree, path, template=None):
	parts = _parts(path)
	name = parts.pop()
	d = _parent(tree, parts)
	key = fold(name)
	if key in d["children"]:
		fail("path already present in this layer: " + path)
	e = new_entry(name, False)
	if template is not None:
		e["raw"][:] = template
	e["raw"][2:18] = bytes(16)
	e["kind"] = "hidden"
	e["size"] = 0
	e["address"] = 0
	d["children"][key] = e
	return e


def build_rofs(tree, limit=None, keep_order=False):
	header = bytearray(tree["header"])
	base = tree["adjustment"]
	if limit is None:
		limit = tree["max_size"] or 0xffffffff
	if struct.unpack_from("<I", header, 40)[0]:
		fail("rebuilding images with a nonzero ROFS checksum is not supported")
	dirs, ordered, dir_off, file_off = [], {}, {}, {}

	def entry_len(e):
		return align(ENTRY_SIZE + len(e["name"]) * 2)

	def total(es):
		if not es:
			return 0
		return sum(entry_len(e) for e in es) - entry_len(es[-1]) + ENTRY_SIZE + len(es[-1]["name"]) * 2

	at = [len(header)]

	def layout(d):
		es = []
		items = list(d["children"].items())
		if not keep_order:
			items = sorted(items, key=lambda kv: kv[0])
		for _, e in items:
			es.extend([e] * e.get("copies", 1))
		subdirs = [e for e in es if "children" in e]
		fl = [e for e in es if "children" not in e]
		size = DIR_SIZE + total(subdirs)
		fsize = total(fl)
		if size > 0xffff or len(fl) > 0xffff or fsize > 0x40000:
			fail("directory exceeds index capacity")
		ordered[id(d)] = (subdirs, fl, size, fsize)
		dirs.append(d)
		dir_off[id(d)] = at[0]
		at[0] += align(size + align(4 + 2 * len(es)))
		for s in subdirs:
			layout(s)

	layout(tree["root"])
	files_at = at[0]
	for d in dirs:
		file_off[id(d)] = at[0]
		at[0] += align(ordered[id(d)][3])
	content_at = at[0]
	cap = min(limit, tree["max_size"] or 0xffffffff, 0xfffffffe - base)
	if content_at > cap or content_at - len(header) > METADATA_LIMIT:
		fail("rebuilt metadata exceeds available space")
	meta = bytearray(b"\xff" * (content_at - len(header)))
	payload = []

	def write_entry(e, offset, size, address):
		meta[offset:offset + ENTRY_SIZE] = e["raw"]
		length = ENTRY_SIZE + len(e["name"]) * 2
		struct.pack_into("<H", meta, offset, align(length))
		meta[offset + 18] = ENTRY_SIZE
		struct.pack_into("<II", meta, offset + 20, size, address)
		meta[offset + 29] = len(e["name"])
		meta[offset + ENTRY_SIZE:offset + length] = e["name"].encode("utf-16-le")
		return align(length)

	for d in dirs:
		subdirs, fl, size, fsize = ordered[id(d)]
		start = dir_off[id(d)] - len(header)
		fstart = file_off[id(d)] - len(header)
		struct.pack_into("<H", meta, start, size)
		meta[start + 2] = d["padding"]
		meta[start + 3] = DIR_SIZE
		struct.pack_into("<II", meta, start + 4, file_off[id(d)] + base if fsize else 0, fsize)
		index = start + size
		struct.pack_into("<HH", meta, index, len(subdirs), len(fl))
		index += 4
		at_of = {}
		offset = start + DIR_SIZE
		for e in subdirs:
			at_of[id(e)] = (offset - start) // 4
			offset += write_entry(e, offset, ordered[id(e)][2], dir_off[id(e)] + base)
		for e in sorted(subdirs, key=lambda e: fold(e["name"])):
			struct.pack_into("<H", meta, index, at_of[id(e)])
			index += 2
		offset = fstart
		lookup = []
		for e in fl:
			lookup.append((fold(e["name"]), (offset - fstart) // 4))
			if "data" in e:
				size_ = len(e["data"])
				address = at[0] + base
				padded = align(size_)
				if at[0] + padded > cap:
					fail("rebuilt image exceeds available space")
				payload.append(e["data"])
				payload.append(b"\xff" * (padded - size_))
				at[0] += padded
			else:
				size_, address = e["size"], e["address"]
			offset += write_entry(e, offset, size_, address)
		for _, word in sorted(lookup, key=lambda x: x[0]):
			struct.pack_into("<H", meta, index, word)
			index += 2
	struct.pack_into("<III", header, 12, files_at - len(header), files_at + base, content_at - files_at)
	struct.pack_into("<I", header, 36, at[0])
	return bytes(header) + bytes(meta) + b"".join(payload)
