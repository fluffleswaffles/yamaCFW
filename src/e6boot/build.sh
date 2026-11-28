#!/usr/bin/env bash
# builds e6boot (the pre-desktop linux/symbian menu + the linux launcher) and
# its ssm command list
HERE="$(cd "$(dirname "$0")" && pwd)"
CFW="$(cd "$HERE/../.." && pwd)"
OUT="$CFW/build/e6boot"
source "$CFW/tools/symbuild.sh"

# a window group in front of everything
symexe e6boot 0xe1000090 SwEvent+ReadDeviceData+ReadUserData+Location+NetworkServices+DiskAdmin "$HERE/e6boot_app.cpp" "EFSRV WS32 GDI ETEL ETELMM"

for d in c z; do
	python3 - "$CFW/tools" "$d" "$OUT" <<'EOF2'
import sys
sys.path.insert(0, sys.argv[1])
import ssmrsc
drive, out = sys.argv[2:]
exe = r"%s:\sys\bin\e6boot_0xe1000090.exe" % drive
for name, lid, prio, args, behav, tmo in (
		("e6boot", 0x33, 0xffe8, "", 2, 300000),
		("e6boot34", 0x34, 0xffe0, "handoff", 2, 60000)):
	cmd = ssmrsc.process_cmd(exe, args, severity=0, behaviour=behav, timeout=tmo, retries=0, priority=prio)
	data = ssmrsc.build(lid, [cmd])
	lst = ssmrsc.dump(data)
	c = lst[0]["commands"][0]
	assert lst[0]["list"] == lid and c["priority"] == prio and c["behaviour"] == ssmrsc.BEHAV[behav]
	assert c["severity"] == 0 and c["timeout"] == tmo and c["retries"] == 0 and c["args"] == args
	path = "%s/%s-%s.rsc" % (out, name, drive)
	open(path, "wb").write(data)
	print(path, len(data), c["name"], c["args"])
EOF2
done

symsis e6boot 0xe1000090
