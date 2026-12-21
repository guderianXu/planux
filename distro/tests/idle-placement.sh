#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
# Never scan or move other tasks on the test host.
cc -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror -I"$root/src" \
    -ffunction-sections -Wl,--gc-sections -x c - -o check <<'EOF'
#define main powerd_main
#include "powerd.c"
#undef main
#include <assert.h>

int main(void)
{
    cpu_set_t e, p, before, current;
    assert(idle_cpu_list("0,2-4,9", &e) && CPU_COUNT(&e) == 5 && CPU_ISSET(4, &e));
    assert(!idle_cpu_list("2-1", &e) && !idle_cpu_list("1,", &e));
    assert(!idle_cpu_list("", &e) && !idle_cpu_list("10240", &e));
    assert(!sched_getaffinity(0, sizeof(before), &before));
    if (CPU_COUNT(&before) < 2) return 77;
    int first = 0;
    while (!CPU_ISSET(first, &before)) ++first;
    CPU_ZERO(&e);
    CPU_SET(first, &e);
    CPU_XOR(&p, &before, &e);
    struct idle_group group = {0};
    idle_place(&group, getpid(), &e, &p);
    assert(group.count == 1);
    group.active = 1;
    assert(!sched_getaffinity(0, sizeof(current), &current) && CPU_EQUAL(&current, &e));
    int input[2];
    assert(!pipe2(input, O_NONBLOCK | O_CLOEXEC));
    struct pollfd polls[MAX_INPUTS] = {0};
    struct input_device inputs[MAX_INPUTS] = {0};
    for (int i = 0; i < MAX_INPUTS; ++i) polls[i].fd = -1;
    polls[0] = (struct pollfd){.fd = input[0], .events = POLLIN};
    inputs[0].activity = 1;
    time_t last = 0;
    struct input_event motion = {.type = EV_REL, .code = REL_X, .value = 1};
    assert(write(input[1], &motion, sizeof(motion)) == sizeof(motion));
    assert(poll(polls, MAX_INPUTS, 100) == 1);
    collect_input(polls, inputs, &last);
    assert(awake_time() - last < 15);
    idle_placement(&group, 0);
    assert(!sched_getaffinity(0, sizeof(current), &current) && CPU_EQUAL(&current, &before));
    idle_place(&group, getpid(), &e, &p);
    assert(!sched_setaffinity(0, sizeof(p), &p));
    idle_restore(&group);
    assert(!sched_getaffinity(0, sizeof(current), &current) && CPU_EQUAL(&current, &p));
    idle_place(&group, getpid(), &e, &p);
    assert(!group.count);
    return 0;
}
EOF
./check
echo 'CPU list parsing, input wake and affinity ownership checks passed'
