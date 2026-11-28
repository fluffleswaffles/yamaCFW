#!/usr/bin/env bash
# mbmtest: fbserv loads and plays E:\Startup.mbm (C:\mbmtest.log)
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$(cd "$HERE/../.." && pwd)/build/mbmtest"
source "$HERE/../../tools/symbuild.sh"
symexe mbmtest 0xe1000092 None "$HERE/mbmtest_app.cpp" "EFSRV WS32 GDI FBSCLI"
symsis mbmtest 0xe1000092
