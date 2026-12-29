"""Synthetic powerd reports; no sleep, device changes or privileged operations."""
import contextlib
import io
from pathlib import Path
import sys
import unittest
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from lid_compare import check_pair, check_policy, compare, history, sample, pmc_events, report_pmc

LID = ('uptime 3001s: resumed, wakes 1, elapsed 1806 s, suspended 1800000 ms, '
       'battery drop 501667 uWh (~1000 mW over lid interval), wake filtered: mouse')
WAKE = ('uptime 3000s: hybrid [s2idle] deep, suspended 1799999 ms, IRQ 9, '
        'entry+resume 5800 ms, lock notified +23 us, LPIT CPU 0 us, LPIT system 0 us')


class Compare(unittest.TestCase):
    def test_pmc_callbacks(self):
        prefix = '[  34.550123] intel_pmc_core INT33A1:00: '
        rows = [prefix + msg for msg in (
            'CPU did not enter Package C10!!! (Package C10 cnt=0x0)',
            'Prev Package C2 cnt = 0xff, Current Package C2 cnt = 0x101',
            'Prev Package C6 cnt = 0xff, Current Package C6 cnt = 0x0',
            'Prev Package C7 cnt = 0xff, Current Package C8 cnt = 0xff',
            'Prev Package C10 cnt = 0x0, Current Package C10 cnt = 0x0',
            'CPU did not enter SLP_S0!!! (S0ix cnt=0)',
            'PMC0:CLK_REQ                     1   ',
            'SLP_S0_DBG: USB                   State: No')]
        first, second = pmc_events(rows)
        self.assertEqual(first['package_delta'], {'C2': 2, 'C6': None, 'C10': 0})
        self.assertEqual(second['line'], 6)
        self.assertEqual(second['platform_bits'], [['PMC0', 'CLK_REQ', '1'], ['SLP_S0_DBG', 'USB', 'No']])
        self.assertEqual(second['package_delta'], {})

    def test_pmc_unrelated(self):
        header = '[  10.000] intel_pmc_core INT33A1:00: CPU did not enter SLP_S0!!!'
        for stamp, dev in [('12.000', '00'), ('1.000', '00'), ('10.001', '01')]:
            detail = f'[{stamp}] intel_pmc_core INT33A1:{dev}: PMC0:CLK_REQ 1'
            event, = pmc_events([header, detail])
            self.assertFalse(event['platform_bits'])
        with tempfile.TemporaryDirectory() as root:
            log = Path(root) / 'kernel'
            log.write_text(header.replace('intel_pmc_core', 'other'))
            with self.assertRaisesRegex(ValueError, '不能据此'):
                report_pmc(log, False)

    def test_policy(self):
        check_policy('quiet planux.lid_trace=0 -- planux.lid_trace=1')
        for option in ('planux.lid_zero_mw=1000', 'planux.lid_usb=1', 'planux.lid_usb=2', 'planux.lid_devices=1', 'planux.lid_trace=1', 'planux.lid_budget_mwh=500'):
            with self.assertRaises(ValueError):
                check_policy('quiet ' + option)

    def test_history(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / 'history.tsv'
            self.assertEqual(check_pair(LID, WAKE, path), {})
            row = f'v1\t1195\t0\t0\t0\toff\t0\t0\t1\t0\t{LID}\t{WAKE}\t\n'
            path.write_text(row + row.replace(WAKE, ''))
            self.assertEqual(list(history(path))[1]['wake'], '')
            self.assertEqual(check_pair(LID, WAKE, path), {'start_s': 1195})
            with self.assertRaises(ValueError):
                check_pair(LID, WAKE.replace('IRQ 9', 'IRQ 8'), path)
            for bad in ('', 'partial', row * 33, row.replace('v1', 'v2'),
                        row.replace('off\t0', 'off\t1'), row.replace('\t1\t', '\t2\t')):
                path.write_text(bad)
                with self.assertRaises(ValueError):
                    check_pair(LID, WAKE, path)

    def test_residency(self):
        s = sample(LID, WAKE, 's2idle', 3010)
        self.assertEqual((s['cpu_us'], s['system_us'], s['mw']), (0, 0, 1000))
        deep = WAKE.replace('[s2idle] deep', 's2idle [deep]')
        self.assertNotIn('system_us', sample(LID, deep, 'deep', 3010))
        self.assertNotIn('cpu_us', sample(LID, WAKE.split(', LPIT')[0], 's2idle', 3010))

    def test_reject_unpaired(self):
        for wake in [WAKE.replace('3000s', '3002s'), WAKE.replace('3000s', '2980s'),
                     WAKE.replace('1799999', '1600000'), WAKE.replace('hybrid', 'disk'),
                     WAKE.replace('[s2idle] deep', 's2idle [deep]')]:
            with self.assertRaises(ValueError):
                sample(LID, wake, 's2idle', 3010)
        with self.assertRaises(ValueError):
            sample(LID, WAKE, 's2idle', 4000)

    def test_reject_bad_sample(self):
        for lid in [LID.replace('wakes 1', 'wakes 2'), LID.replace('resumed', 'restored from disk'),
                    LID.replace('1000 mW', '500 mW'), LID.split(', battery')[0],
                    LID + ', PM fail +1', LID + ', restore failed: mouse', LID + ', RAM fallback after: Input/output error']:
            with self.assertRaises(ValueError):
                sample(lid, WAKE, 's2idle', 3010)

    def test_groups(self):
        base = sample(LID, WAKE, 's2idle', 3010)
        rows = [dict(base, kernel='test', driver='test', threshold='256', mode=mode, boot=mode, end=i)
                for mode in ('s2idle', 'deep') for i in range(3)]
        output = io.StringIO()
        with contextlib.redirect_stdout(output):
            compare(rows)
        self.assertEqual(output.getvalue().count('1000 mW'), 2)
        for mismatched in [rows[:-1], rows + rows[:1], rows + [dict(rows[0], end=5, path='memory')],
                           rows + [dict(rows[0], end=5, suspended_ms=700000)]]:
            with self.assertRaises(ValueError):
                compare(mismatched)


if __name__ == '__main__':
    unittest.main()
