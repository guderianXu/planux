#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
cc -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror -I"$root/src" \
    "$root/src/power.c" -x c - -o check <<'EOF'
#include "idle-epp.h"
#include <assert.h>

static void fixture(const char *name, const char *value)
{
    FILE *f = fopen(name, "w");
    assert(f && fprintf(f, "%s\n", value) > 0 && !fclose(f));
}

int main(void)
{
    struct idle_epp state = {0};
    assert(!idle_load_low());
    idle_update(&state, 1, "policy*");
    assert(!state.active);
    fixture("policy0", "balance_performance");
    fixture("policy1", "performance");
    fixture("policy2", "balance_power");
    fixture("policy3", "balance_performance");
    idle_update(&state, 1, "policy*");
    assert(state.active && idle_matches("policy0", "balance_power"));
    assert(idle_matches("policy1", "performance"));
    fixture("policy3", "power");
    idle_update(&state, 1, "policy*");
    idle_update(&state, 0, "policy*");
    assert(!state.active && idle_matches("policy0", "balance_performance"));
    assert(idle_matches("policy1", "performance"));
    assert(idle_matches("policy2", "balance_power"));
    assert(idle_matches("policy3", "power"));
    idle_update(&state, 1, "policy*");
    idle_update(&state, 0, "policy*");
    assert(idle_matches("policy0", "balance_performance"));
}
EOF
./check
echo 'Idle EPP ownership and restore checks passed'
