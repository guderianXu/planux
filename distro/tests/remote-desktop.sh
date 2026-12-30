#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
src="$root/package/planux-remote-desktop"
test_bin=$(mktemp)
trap 'rm -f -- "$test_bin" "$test_bin.so"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -I"$src" \
    "$src/session-policy.c" "$root/tests/remote-desktop.c" -o "$test_bin"
"$test_bin"
"${CC:-cc}" -std=c11 -fPIC -shared "$src/session-policy.c" -o "$test_bin.so"
python3 -I "$root/tests/remote-takeover.py" "$src/broker.py" "$test_bin.so"
python3 -I "$root/tests/remote-files.py" "$src/planux-rdp-files"
if [[ ${1:-} == --with-channels ]]; then
    # Native Planux also ships the server library on systems whose SDK
    # includes only the common FreeRDP and WinPR pkg-config manifests.
    "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-deprecated-declarations \
        "$root/tests/remote-channels.c" -lfreerdp-server3 \
        $(pkg-config --cflags --libs freerdp3 winpr3 libcrypto) -pthread -o "$test_bin"
    "$test_bin"
    if pkg-config --exists openh264 libswscale libavutil; then
        "${CC:-cc}" -std=gnu11 -Wall -Wextra -Werror -Wno-deprecated-declarations \
            -DPLANUX_RDP_AVC "$root/tests/remote-channels.c" -lfreerdp-server3 \
            $(pkg-config --cflags --libs freerdp3 winpr3 libcrypto openh264 libswscale libavutil) \
            -pthread -o "$test_bin"
        "$test_bin"
    fi
    "${CXX:-c++}" -std=c++17 -fPIC -Wall -Wextra -Werror "$root/tests/remote-clipboard.cpp" \
        $(pkg-config --cflags --libs Qt6Gui) -o "$test_bin"
    "$test_bin"
    "${CXX:-c++}" -std=c++17 -fPIC -Wall -Wextra -Werror "$root/tests/remote-display.cpp" \
        $(pkg-config --cflags --libs Qt6Quick Qt6Network xkbcommon) -o "$test_bin"
    if [[ $EUID == 0 ]]; then
        "$test_bin"
    else
        unshare -Ur "$test_bin"
    fi
fi
