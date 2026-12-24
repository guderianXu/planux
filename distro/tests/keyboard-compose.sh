#!/bin/dash
# Test libxkbcommon against the installed tables without user overrides.
set -eu
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cat >"$tmp/check.c" <<'EOF'
#include <stdio.h>
#include <string.h>
#include <xkbcommon/xkbcommon-compose.h>
#include <xkbcommon/xkbcommon-keysyms.h>
int main(int argc, char **argv)
{
    struct xkb_context *ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    if (!ctx) return 1;
    for (int i = 1; i < argc; ++i) {
        struct xkb_compose_table *table = xkb_compose_table_new_from_locale(
            ctx, argv[i], XKB_COMPOSE_COMPILE_NO_FLAGS);
        if (!table) return 2;
        struct xkb_compose_state *state = xkb_compose_state_new(table, XKB_COMPOSE_STATE_NO_FLAGS);
        if (!state) return 3;
        xkb_compose_state_feed(state, XKB_KEY_Multi_key);
        xkb_compose_state_feed(state, XKB_KEY_apostrophe);
        xkb_compose_state_feed(state, XKB_KEY_e);
        char text[16];
        if (xkb_compose_state_get_status(state) != XKB_COMPOSE_COMPOSED ||
            xkb_compose_state_get_utf8(state, text, sizeof text) != 2 ||
            strcmp(text, "\xc3\xa9")) return 4;
        printf("%s: Compose + apostrophe + e = %s\n", argv[i], text);
        xkb_compose_state_unref(state);
        xkb_compose_table_unref(table);
    }
    xkb_context_unref(ctx);
    return 0;
}
EOF
cc -std=c11 -Wall -Werror "$tmp/check.c" -o "$tmp/check" $(pkg-config --cflags --libs xkbcommon)
env -i HOME="$tmp" LANG=C.UTF-8 "$tmp/check" C.UTF-8 C.utf8 en_US.UTF-8 zh_CN.UTF-8 zh_CN.utf8 C
