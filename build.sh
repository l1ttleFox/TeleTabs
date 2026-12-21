#!/usr/bin/env bash
# Cross-compile the Windows app and the integration test with Zig 0.14.1.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p build
(cd src && zig rc /fo ../build/app.res app.rc)
flags=(-target x86_64-windows-gnu -std=c++17 -O2 -s -Wall -Wextra -DUNICODE -D_UNICODE -DNOMINMAX -municode)
zig c++ "${flags[@]}" -Wl,--subsystem,windows src/main.cpp build/app.res \
    -lole32 -luuid -lgdi32 -luser32 -ladvapi32 -ldwmapi -o build/TeleTabs.exe
zig c++ "${flags[@]}" tests/smoke.cpp -luser32 -o build/TeleTabsTests.exe
