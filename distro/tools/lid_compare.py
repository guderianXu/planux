"""Read-only FX507VV lid sleep comparison. Never initiate sleep or change PM policy."""
import argparse
import json
import os
from pathlib import Path
import re
from statistics import median
import time


def read(path):
    return Path(path).read_text().strip()


def require(condition, reason):
    if not condition:
        raise ValueError(reason)


def check_policy(cmdline):
    for option in cmdline.split():
        if option == '--':
            break
        key, _, value = option.partition('=')
        if key in ('planux.lid_zero_mw', 'planux.lid_usb', 'planux.lid_devices', 'planux.lid_trace', 'planux.lid_budget_mwh'):
            require(value == '0', '对照时请关闭零驻留耗电保护、USB 策略、设备采样、持久追踪和耗电预算')


def configuration():
    modes = read('/sys/power/mem_sleep')
    selected = re.search(r'\[(s2idle|deep)\]', modes)
    require(selected and {'s2idle', 'deep'} <= set(modes.replace('[', '').replace(']', '').split()),
            f'需要 s2idle 与 deep 两种模式，当前为 {modes}')
    mode = selected[1]
    nv = '/sys/module/nvidia/parameters/'
    s0ix = read(nv + 'NVreg_EnableS0ixPowerManagement')
    board = read('/sys/class/dmi/id/board_name')
    version = read('/sys/module/nvidia/version')
    print(f'{board}  {os.uname().release}  {modes}  NVIDIA {version}  S0ix={s0ix}')
    require(board == 'FX507VV', '本对照配置仅针对 FX507VV')
    require(s0ix == ('1' if mode == 's2idle' else '0'), 'NVIDIA S0ix 与睡眠模式不匹配，检查启动配置')
    require(read(nv + 'pm_hibernate_balanced') == '1', '混合睡眠回调保护未开启')
    require('[none]' in read('/sys/power/pm_test'), '内核正在执行 PM 测试')
    check_policy(read('/proc/cmdline'))
    return dict(mode=mode, kernel=os.uname().release, driver=version,
                threshold=read(nv + 'NVreg_S0ixPowerManagementVideoMemoryThreshold'))


def battery_check():
    battery = Path('/sys/class/power_supply/BAT0')
    status = read(battery / 'status')
    now, full = (int(read(battery / name)) for name in ('energy_now', 'energy_full'))
    print(f'BAT0: {status}, {now} / {full} uWh')
    require(read('/sys/class/power_supply/ADP0/online') == '0' and status == 'Discharging'
            and 0 < now < full, '请拔电，等能量读数从满电下降后再测')
    require(now > full * 0.3, '建议先充电，避免触发保留电量保护')


HISTORY = Path('/run/planux-lid-history.tsv')


def history(path=HISTORY):
    # Empty final fields matter (no transition or no early IRQ).
    lines = path.read_text(encoding='ascii').splitlines()
    require(0 < len(lines) <= 32, '合盖历史为空或超过上限')
    for line in lines:
        fields = line.split('\t')
        require(len(fields) == 13 and fields[0] == 'v1', '合盖日志版本或格式无效')
        _, start, error, fallback, budget, state, early, mem, hybrid, disk, lid, wake, first = fields
        yield dict(start_s=int(start), error=int(error), fallback_error=int(fallback),
                   budget_mwh=int(budget), budget_state=state, early_wakes=int(early),
                   memory_requests=int(mem), hybrid_requests=int(hybrid), disk_requests=int(disk),
                   lid=lid, wake=wake, first_early=first)


def check_pair(lid, wake, path=HISTORY):
    try:
        latest = next(history(path))
    except FileNotFoundError:
        return {}  # Older powerd: use timing and duration checks only.
    require(latest['lid'] == lid and latest['wake'] == wake,
            '最近合盖与唤醒不是同一轮，或日志尚未发布')
    require(not any(latest[k] for k in ('error', 'fallback_error', 'early_wakes', 'budget_mwh')),
            '合盖历史存在错误、提前唤醒或耗电预算')
    require(latest['memory_requests'] + latest['hybrid_requests'] == 1 and not latest['disk_requests'],
            '存在重试、取消或磁盘休眠请求')
    return {'start_s': latest['start_s']}


def sample(lid, wake, mode, uptime):
    # The two files are published independently. Manual sleep replaces only wake.
    a = re.match(r'uptime (\d+)s: resumed, wakes 1, elapsed (\d+) s, suspended (\d+) ms, '
                 r'battery drop (\d+) uWh \(~(\d+) mW over lid interval\)', lid)
    require(a and not any(s in lid for s in ('failed:', 'fallback', 'disk trigger:', 'PM fail +')),
            '需要单次正常开盖、持续放电且有有效功耗估算的记录')
    end, elapsed, suspended, drop, mw = map(int, a.groups())
    b = re.match(r'uptime (\d+)s: (hybrid|memory) ([^,]+), suspended (\d+) ms, '
                 r'IRQ (\d+|unavailable), entry\+resume (\d+) ms', wake)
    require(b and f'[{mode}]' in b[3].split() and 0 <= end - int(b[1]) <= 5
            and abs(suspended - int(b[4])) <= 100 and 0 <= uptime - end <= 600,
            '合盖与唤醒记录不匹配、模式已变或开盖已超过 10 分钟')
    require(suspended >= 600000 and elapsed >= 600 and 0 < mw and abs(drop * 3.6 / elapsed - mw) <= 0.51,
            '时长或耗电读数无效')
    row = dict(end=end, path=b[2], elapsed_s=elapsed, suspended_ms=suspended, drop_uwh=drop,
               mw=mw, irq=b[5], entry_resume_ms=int(b[6]))
    if mode == 's2idle':
        for key, value in re.findall(r'LPIT (CPU|system) (\d+) us', wake):
            row[key.lower() + '_us'] = int(value)
    return row


def compare(rows):
    require(rows and all(r['mode'] in ('deep', 's2idle') for r in rows), '没有记录或模式无效')
    require(len({(r['boot'], r['end']) for r in rows}) == len(rows), '发现重复记录')
    require(len({(r['kernel'], r['driver'], r['threshold'], r['path']) for r in rows}) == 1,
            '请使用同一内核、驱动、显存阈值和睡眠路径')
    groups = {mode: [r for r in rows if r['mode'] == mode] for mode in ('s2idle', 'deep')}
    require(all(len(group) >= 3 for group in groups.values()), '两组各需至少三轮有效记录')
    times = [r['suspended_ms'] for r in rows]
    require(max(times) <= min(times) * 1.2, '挂起时长相差超过 20%，请统一测试时长')
    for mode, group in groups.items():
        watts = [r['mw'] for r in group]
        overhead = median(r['entry_resume_ms'] for r in group)
        print(f'{mode}: n={len(group)}, 合盖区间中位数 {median(watts):g} mW '
              f'({min(watts)}–{max(watts)}), 进入+恢复中位数 {overhead:g} ms')


# Linux intel/pmc/core.c: pmc_core_resume_common emits one header per
# failed resume callback, not necessarily one per lid cycle.
PMC_LINE = re.compile(r'^(?:<\d+>)?\[\s*(\d+\.\d+)\]\s+intel_pmc_core (\S+):\s+(.*)$')
PMC_HEADER = re.compile(r'CPU did not enter (Package C\d+|SLP_S0)!!!(?: \(.*\))?')
PMC_COUNT = re.compile(r'Prev Package (C\d+) cnt = 0x([\da-f]{1,16}), Current Package \1 cnt = 0x([\da-f]{1,16})')
PMC_BIT = re.compile(r'(PMC\d+):(.{1,80}?)\s+([01])|SLP_S0_DBG: (.{1,80}?)\s+State: (Yes|No)')


def pmc_events(lines):
    event = None
    for number, line in enumerate(lines, 1):
        match = PMC_LINE.fullmatch(line.rstrip())
        if not match:
            continue
        stamp, device, message = match.groups()
        header = PMC_HEADER.fullmatch(message)
        # Never attach orphan details to a different device or a later boot.
        if event and (header or device != event['device'] or not 0 <= float(stamp) - float(event['time']) <= 1):
            yield event
            event = None
        if header:
            event = dict(line=number, time=stamp, device=device, failed=header[1],
                         package_delta={}, platform_bits=[])
        elif event and event['failed'] != 'SLP_S0':
            count = PMC_COUNT.fullmatch(message)
            if count:
                state = count[1]
                delta = int(count[3], 16) - int(count[2], 16)
                values = event['package_delta']
                values[state] = delta if delta >= 0 and state not in values else None
        elif event:
            bit = PMC_BIT.fullmatch(message)
            if bit:
                event['platform_bits'].append([bit[1] or 'SLP_S0_DBG', bit[2] or bit[4], bit[3] or bit[5]])
    if event:
        yield event


def report_pmc(path, as_json):
    found = False
    with path.open(encoding='utf-8', errors='replace') as lines:
        for event in pmc_events(lines):
            found = True
            if as_json:
                print(json.dumps(event))
                continue
            print('行 {line} [{time}] {device}: PMC 报告未进入 {failed}'.format(**event))
            if event['failed'] == 'SLP_S0':
                print('  平台原始状态（不是阻塞判定）：')
                for source, name, value in event['platform_bits']:
                    print(f'  {source} {name}={value}')
            else:
                for state, delta in event['package_delta'].items():
                    print(f'  {state} 原始计数增量：{delta if delta is not None else "不可用"}')
            if not event['platform_bits'] and not event['package_delta']:
                print('  未匹配到明细')
    require(found, '未找到可识别的 Intel PMC 失败记录，不能据此确认进入 S0ix')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest='command', required=True)
    pmc = commands.add_parser('pmc', help='离线解析指定的原始 dmesg 日志，逐次显示 Intel PMC 失败记录')
    pmc.add_argument('log', type=Path)
    pmc.add_argument('--json', action='store_true', help='输出 JSON Lines')
    commands.add_parser('check')
    logs = commands.add_parser('history', help='本次启动的合盖历史，最新在前')
    logs.add_argument('--json', action='store_true', help='输出 JSON Lines')
    record = commands.add_parser('record')
    record.add_argument('directory', type=Path)
    record.add_argument('--verified', action='store_true', required=True,
                        help='确认亮屏、解锁、原应用、GPU、网络和音频等恢复正常')
    commands.add_parser('compare').add_argument('directory', type=Path)
    args = parser.parse_args()
    try:
        if args.command == 'pmc':
            return report_pmc(args.log, args.json)
        if args.command == 'history':
            require(HISTORY.exists(), '暂无合盖历史，请确认新版服务已部署且完成过合盖周期')
            for event in history():
                if args.json:
                    print(json.dumps(event))
                else:
                    print('start={start_s}s errno={error} fallback_errno={fallback_error} '
                          'budget={budget_mwh}mWh/{budget_state} early={early_wakes} '
                          'requests=M:{memory_requests} H:{hybrid_requests} D:{disk_requests}'.format(**event))
                    for field in ('lid', 'wake', 'first_early'):
                        if event[field]:
                            print('  ' + event[field])
            return
        if args.command == 'compare':
            compare([json.loads(read(p)) for p in args.directory.glob('lid-*.json')])
            return
        row = configuration()
        if args.command == 'check':
            battery_check()
            print('可开始有人值守的合盖对照，建议每轮 30 分钟。')
            return
        lid = read('/run/planux-last-lid')
        wake = read('/run/planux-last-wake')
        row.update(check_pair(lid, wake))
        require(lid == read('/run/planux-last-lid') and wake == read('/run/planux-last-wake'), '正在更新睡眠记录')
        row.update(sample(lid, wake, row['mode'], int(time.clock_gettime(time.CLOCK_BOOTTIME))))
        row['boot'] = read('/proc/sys/kernel/random/boot_id')
        args.directory.mkdir(parents=True, exist_ok=True, mode=0o700)
        path = args.directory / f"lid-{row['boot']}-{row['end']}.json"
        with path.open('x') as out:
            print(json.dumps(row), file=out)
        print(f"{path}: {row['mw']} mW, IRQ {row['irq']}")
    except (OSError, ValueError, KeyError, TypeError) as exc:
        parser.exit(1, f'{exc}\n')


if __name__ == '__main__':
    main()
