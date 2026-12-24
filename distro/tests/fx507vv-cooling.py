"""Exercise fan staging and cleanup without touching hardware."""
from pathlib import Path
import runpy
import tempfile
import unittest
from unittest.mock import patch

module = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/fx507vv-cooling.py'))
Cooling = module['Cooling']


class TestCooling(unittest.TestCase):
    def setUp(self):
        work = tempfile.TemporaryDirectory()
        self.addCleanup(work.cleanup)
        root = Path(work.name)
        Cooling.__init__.__globals__['SYS'] = root
        values = {'class/dmi/id/board_name': 'FX507VV', 'firmware/acpi/platform_profile': 'performance',
                  'class/power_supply/ADP0/online': 1, 'class/hwmon/hwmon0/name': 'asus',
                  'class/hwmon/hwmon0/fan1_label': 'cpu_fan', 'class/hwmon/hwmon0/fan1_input': 4400,
                  'class/thermal/thermal_zone0/type': 'x86_pkg_temp', 'class/thermal/thermal_zone0/temp': 89000,
                  'devices/system/cpu/cpu0/thermal_throttle/package_throttle_total_time_ms': 0}
        curve = 'class/hwmon/hwmon1/'
        values.update({curve+'name': 'asus_custom_fan_curve', curve+'pwm1_enable': 2, curve+'pwm2_enable': 2})
        for i, temp in enumerate((50, 65, 69, 73, 77, 81, 96, 97), 1):
            values[curve+f'pwm1_auto_point{i}_temp'] = temp
            values[curve+f'pwm1_auto_point{i}_pwm'] = module['STOCK'][i-1]
        for path, value in values.items():
            (root/path).parent.mkdir(parents=True, exist_ok=True)
            (root/path).write_text(str(value))
        self.c = Cooling()

    def test_restore(self):
        self.c.measure = self.c.check
        self.c.trial()
        self.c.check()

    def test_stop(self):
        def hot(active):
            (self.c.zone/'temp').write_text('99000')
            self.c.sample(active)
        self.c.measure = hot
        with self.assertRaisesRegex(RuntimeError, 'Stop'):
            self.c.trial()
        self.c.check()

    def test_preserve_custom(self):
        self.c.points[0].write_text('22')
        with self.assertRaisesRegex(RuntimeError, 'Unexpected curve'):
            self.c.trial()
        self.assertEqual(self.c.points[0].read_text(), '22')

    def test_unplug(self):
        def unplug(active):
            (self.c.curve.parents[2]/'class/power_supply/ADP0/online').write_text('0')
            self.c.sample(active)
        self.c.measure = unplug
        with self.assertRaisesRegex(RuntimeError, 'Need AC'):
            self.c.trial()
        self.assertEqual(self.c.enable.read_text().strip(), '2')
        self.assertEqual(tuple(int(p.read_text()) for p in self.c.points), module['STOCK'])

    def test_interrupt_benchmark(self):
        self.c.benchmark = True
        with patch.object(module['subprocess'], 'Popen') as launch, \
                patch.object(self.c, 'monitor', side_effect=KeyboardInterrupt):
            worker = launch.return_value
            worker.poll.return_value = None
            with self.assertRaises(KeyboardInterrupt):
                self.c.trial()
            self.assertEqual(worker.kill.call_count, 2)
            self.assertEqual(worker.wait.call_count, 2)
        self.c.check()


if __name__ == '__main__':
    unittest.main()
