#!/usr/bin/env python3
import json
from pathlib import Path
import runpy
import shutil
import subprocess
import tempfile
import unittest

TOOL = Path(__file__).resolve().parents[1] / 'tools/planux-update'
plan = runpy.run_path(str(TOOL))['plan']


class UpdatePlan(unittest.TestCase):
    def test_installed_update_tools_are_system_changes(self):
        for path in ('distro/tools/planux-update', 'distro/tools/planux-system-update',
                     'distro/package/planux-session/update-extract.c'):
            self.assertEqual(plan([path])['scope'], 'system')

    def test_no_runtime_change(self):
        for paths in ([], ['docs/a.md', 'distro/tests/check.sh']):
            self.assertEqual(plan(paths)['scope'], 'none')

    def test_apps(self):
        result = plan(['3rdparty/plaagent', '3rdparty/pladesk', '3rdparty/placode',
                       '3rdparty/plafox', 'distro/package/planux-plaagent-core/account-models.h'])
        self.assertEqual(result['activation'], 'next-launch')
        self.assertEqual(result['packages'], ['planux-plaagent-core', 'planux-plaagent-desktop',
                                              'planux-placode', 'planux-pladesk', 'planux-plafox'])

    def test_desktop_consumers(self):
        result = plan(['3rdparty/placv', '3rdparty/plaagent'])
        self.assertEqual(result['scope'], 'desktop')
        self.assertEqual(result['activation'], 'next-login')
        self.assertEqual(result['packages'], ['planux-desktop-preview', 'planux-plaagent-core',
                                              'planux-plaagent-desktop', 'planux-placv',
                                              'planux-pladesk', 'planux-player'])
        for path in ('3rdparty/plaos', 'distro/qt-common/PlanuxFinder.h'):
            self.assertIn('planux-plaagent-desktop', plan([path])['packages'])

    def test_login_compositor(self):
        self.assertIn('planux-greeter', plan(['3rdparty/plaos'])['packages'])
        path = '3rdparty/plaos/linux-desktop/greeter-compositor/main.cpp'
        self.assertEqual(plan([path])['packages'], ['planux-greeter'])

    def test_native_verge(self):
        self.assertEqual(plan(['distro/src/plaverge/Main.qml'])['packages'], ['planux-clash-verge'])
        self.assertIn('planux-clash-verge', plan(['distro/qt-common/PlanuxAppMenu.h'])['packages'])

    def test_shared_style(self):
        packages = plan(['distro/window-style/metrics.json'])['packages']
        for consumer in ('planux-greeter', 'planux-plafox'):
            self.assertIn(consumer, packages)

    def test_system_wins(self):
        for path in ('distro/src/init.c', '3rdparty/open-gpu-kernel-modules', 'unknown',
                     'distro/package/planux-player/planux-player.mk',
                     'distro/package/planux-desktop-preview/assets/moonveil/Moonveil-OnDark.svg'):
            result = plan([path, '3rdparty/plaagent'])
            self.assertEqual(result['scope'], 'system')
            self.assertIsNone(result['packages'])

    def test_commit_only_and_rename(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tool = root / 'distro/tools/planux-update'
            tool.parent.mkdir(parents=True)
            shutil.copy(TOOL, tool)

            def git(*args):
                subprocess.check_call(['git', '-c', 'user.name=test', '-c', 'user.email=test@example.org',
                                       '-c', 'commit.gpgsign=false', *args], cwd=root)

            git('init', '-q')
            source = root / 'distro/src/init.c'
            source.parent.mkdir()
            source.write_text('old')
            git('add', '.')
            git('commit', '-qm', 'base')
            (root / 'docs').mkdir()
            source.rename(root / 'docs/a b.md')
            git('add', '-A')
            git('commit', '-qm', 'move')
            (root / 'docs/a b.md').write_text('local')
            git('add', '.')
            cmd = [tool, 'plan', '--json', '--base']
            result = json.loads(subprocess.check_output([*cmd, 'HEAD^']))
            self.assertEqual(result['scope'], 'system')
            self.assertEqual(len(result['changes']), 2)
            self.assertEqual(json.loads(subprocess.check_output([*cmd, 'HEAD']))['scope'], 'none')
            self.assertNotEqual(subprocess.run([*cmd, 'bad-ref'], capture_output=True).returncode, 0)
            self.assertEqual((root / 'docs/a b.md').read_text(), 'local')
            self.assertEqual(subprocess.check_output(['git', 'diff', '--cached', '--name-only'],
                                                     cwd=root), b'docs/a b.md\n')


if __name__ == '__main__':
    unittest.main()
