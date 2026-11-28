#!/usr/bin/env bash
# netprobe: what etel reports about the network (C:\netprobe.log)
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(cd "$HERE/../.." && pwd)/build/netprobe"
source "$HERE/../../tools/symbuild.sh"
symexe netprobe 0xe1000091 ReadDeviceData+ReadUserData+Location+NetworkServices \
	"$HERE/netprobe_app.cpp" "EFSRV ETEL ETELMM ETELPCKT"
symsis netprobe 0xe1000091
