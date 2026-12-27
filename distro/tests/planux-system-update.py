#!/usr/bin/env python3
"""No real EFI, disk, or privileged operations. Optional private namespace exercise."""
from pathlib import Path
from contextlib import nullcontext
import hashlib
import os
import runpy
import struct
import subprocess
import tempfile
import unittest
import uuid
from unittest.mock import patch

TOOL = Path(__file__).resolve().parents[1] / 'tools/planux-system-update'
U = runpy.run_path(str(TOOL))
ENV = U['transition'].__globals__


class Firmware:
    def __init__(self):
        self.values = dict(BootOrder=['0004', '0002'], BootCurrent=['0004'], BootNext=[])
        self.fail = False

    def numbers(self, key):
        return self.values[key]

    def read(self, key):
        return None if key == 'Boot0002' and getattr(self, 'pruned', False) else b'present'

    def on_disk(self, number, loader=None):
        assert number in ('0004', '0005')

    def fallback(self, number, base):
        return ('entry', 'old-loader')

    def create(self, meta):
        return '0005'

    def schedule(self, number):
        self.values['BootNext'] = [number]
        if self.fail:
            raise OSError('power loss')

    def cancel(self):
        self.values['BootNext'] = []

    def reorder(self, order):
        self.values['BootOrder'] = order
        if self.fail:
            raise OSError('power loss')


def accounts(directory, new=False):
    directory.mkdir(parents=True)
    for name in ('passwd', 'group'):
        n = 108 if name == 'passwd' else 114
        text = 'root:x:0:0:root:/root:/bin/sh\n'
        if new:
            text += f'plaos-display:x:{n-1}:113:display:/:/bin/false\n'
        text += f'planux-greeter:x:{n-1+new}:113:greeter:/:/bin/false\n'
        text += f'planux:x:{n+new}:114:desktop:/home/planux:/bin/bash\n'
        (directory / name).write_text(text)
    (directory / 'shadow').write_text('root:!:1::::::\nplanux:local:1::::::\n')
    (directory / 'shadow').chmod(0o600)


class Slots(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.slot = self.root / '.planux-updates/0123456789abcdef'
        self.system = self.slot / 'system'
        for d in (*U['SYSTEM'], 'usr/local'):
            (self.root / d).mkdir(exist_ok=True, parents=True)
            (self.system / d).mkdir(exist_ok=True, parents=True)
        accounts(self.root / 'etc')
        accounts(self.system / 'etc', True)
        (self.root / 'var').mkdir()
        (self.root / 'var/db').write_text('old')
        (self.root / 'etc/secret').write_text('private')
        (self.root / 'etc/sym').symlink_to('../var/db')
        (self.system / 'etc/secret').write_text('factory')
        (self.system / 'etc/inputrc').write_text('new defaults')
        (self.slot / 'boot').write_text('boot')
        self.fw = Firmware()
        self.info = dict(active='', root='a', esp='b', kernel='old')
        self.meta = dict(id=self.slot.name, root='a', esp='b', order=['0004', '0002'], previous='',
                         kernel='new', loader='test', fallback=['entry', 'old-loader'],
                         system_hash=U['tree_hash'](self.system),
                         bootstrap=U['digest'](self.slot / 'boot'),
                         identities=U['id_map'](U['identities'](self.root / 'etc', self.system / 'etc')[0]))
        U['persist'](self.slot, self.meta, 'staged')
        mock = patch.dict(ENV, space_check=lambda info: None, ensure_loader=lambda *args: None,
                          ETC=self.root / 'etc',
                          esp_mount=lambda info: nullcontext(self.root))
        mock.start()
        self.addCleanup(mock.stop)

    def step(self, action, healthy=False):
        return U['transition'](self.slot, self.info, self.fw, action, healthy)

    def boot(self):
        self.fw.values.update(BootNext=[], BootCurrent=['0005'])
        self.info.update(active=self.slot.name, kernel='new')

    def panel_trial(self):
        """Boot the already confirmed kernel via a create-only panel test entry."""
        self.info.update(root=str(uuid.uuid4()), esp=str(uuid.uuid4()))
        self.meta.update(root=self.info['root'], esp=self.info['esp'],
                         loader=rf'\EFI\Planux\update-{self.slot.name}.efi')
        U['persist'](self.slot, self.meta, 'staged')
        self.step('trial')
        self.boot()
        self.step('confirm', True)
        self.fw.values['BootCurrent'] = ['0006']
        self.display_option = 'video=eDP-1:1920x1080@144'
        self.base_args = ('root=PARTUUID=' + self.info['root'] + ' rw noresume init='
                          + str(self.slot / 'boot') + ' acpi_backlight=native')
        self.cmdline = self.root / 'cmdline'
        self.cmdline.write_text(self.base_args + ' ' + self.display_option)
        self.drm = self.root / 'drm'
        self.panel = self.drm / 'card7-eDP-1'
        self.panel.mkdir(parents=True)
        (self.panel / 'status').write_text('connected\n')
        (self.panel / 'enabled').write_text('enabled\n')
        (self.panel / 'modes').write_text('1920x1080\n1920x1080\n')
        self.edid = b'\x00\xff\xff\xff\xff\xff\xff\x00' + bytes(119) + b'\x06'
        (self.panel / 'edid').write_bytes(self.edid)
        self.gpu = self.drm / 'card7/device'
        self.gpu.mkdir(parents=True)
        (self.gpu / 'vendor').write_text('0x10de\n')
        (self.gpu / 'device').write_text('0x28e0\n')
        (self.gpu / 'driver').symlink_to(self.drm / 'nvidia')
        (self.drm / 'nvidia').mkdir()
        self.paths = uuid.UUID(self.info['esp']).bytes_le + (self.meta['loader'] + '\0').encode('utf-16le')
        self.efi = self.root / 'efivars'
        self.efi.mkdir()
        self.write_entry('0005', 'Planux-', self.base_args)
        self.write_entry('0006', 'Planux-144Hz-once-', self.cmdline.read_text())
        real = object.__new__(U['Firmware'])
        real.info = self.info
        self.fw.read = real.read
        self.fw.on_disk = lambda n, *args: b'previous' if n == '0004' else real.on_disk(n, *args)
        scope = patch.dict(ENV, EFI=self.efi, DRM=self.drm, CMDLINE=self.cmdline,
                           STORE=self.slot.parent)
        scope.start()
        self.addCleanup(scope.stop)

    def write_entry(self, number, prefix, options, paths=None, flags=1):
        path = self.paths if paths is None else paths
        entry = struct.pack('<IH', flags, len(path)) + (prefix + self.slot.name + '\0').encode('utf-16le')
        variable = self.efi / ('Boot' + number + U['Firmware'].suffix)
        variable.write_bytes(b'attr' + entry + path + options.encode('utf-16le'))

    def test_confirm_display_preserves_original_and_restores_without_switching_system(self):
        self.panel_trial()
        before = [self.fw.read('Boot'+key) for key in ('0005', '0006')]
        try:
            result = self.step('confirm-panel', True)
        except ValueError as exc:
            self.fail(f'The verified display-only boot was rejected: {exc}')
        self.assertEqual(result['entry'], '0006')
        self.assertEqual(result['phase'], 'confirmed')
        self.assertEqual(result['panel']['edid'], hashlib.sha256(self.edid).hexdigest())
        self.assertEqual(self.fw.numbers('BootOrder'), ['0006', '0005', '0004', '0002'])
        self.assertEqual([self.fw.read('Boot'+key) for key in ('0005', '0006')], before)
        self.assertFalse(self.fw.numbers('BootNext'))
        restored = self.step('rollback-panel')
        self.assertEqual(restored['entry'], '0005')
        self.assertEqual(restored['phase'], 'confirmed')
        self.assertNotIn('panel', restored)
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])

    def test_display_requires_unchanged_running_resume(self):
        self.panel_trial()
        target = dict(offset=7901234, inode=11, size=68 << 30)
        meta = U['load'](self.slot / 'meta.json')
        meta['hibernate'] = target
        U['save'](self.slot / 'meta.json', meta)
        base = self.base_args.replace('noresume', 'resume=PARTUUID=' + self.info['root']
                                      + ' resume_offset=7901234 resumewait')
        self.write_entry('0005', 'Planux-', base)
        self.write_entry('0006', 'Planux-144Hz-once-', base + ' ' + self.display_option)
        self.cmdline.write_text(base + ' ' + self.display_option)
        with patch.dict(ENV, resume_file=lambda: dict(target, offset=2),
                        verify_running_resume=lambda m: None), self.assertRaises(ValueError):
            self.step('confirm-panel', True)
        with patch.dict(ENV, resume_file=lambda: target,
                        verify_running_resume=lambda m: U['require'](False, 'unarmed')), self.assertRaises(ValueError):
            self.step('confirm-panel', True)
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])
        with patch.dict(ENV, resume_file=lambda: target, verify_running_resume=lambda m: None):
            result = self.step('confirm-panel', True)
        self.assertEqual(result['hibernate'], target)
        self.assertTrue(U['boot_arguments'](result).endswith(' acpi_backlight=native ' + self.display_option))
        self.assertIn(' resume_offset=7901234 resumewait ', U['boot_arguments'](result))

    def test_display_does_not_replace_whole_slot_rollback(self):
        self.panel_trial()
        self.step('confirm-panel', True)
        self.assertEqual(self.step('rollback')['phase'], 'rolled-back')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004', '0002'])

    def test_display_confirmation_rejects_foreign_changes(self):
        self.panel_trial()
        correct = self.cmdline.read_text()
        for changed in (correct + ' noresume', correct + ' init=/other', correct + ' ' + self.display_option,
                        correct.replace('@144', '@60'), correct.replace('eDP-1', 'DP-1')):
            with self.subTest(args=changed):
                self.write_entry('0006', 'Planux-144Hz-once-', changed)
                with self.assertRaises(ValueError):
                    self.step('confirm-panel', True)
        for path, flags in [(self.paths + b'x', 1), (self.paths, 3), (self.paths, 0)]:
            self.write_entry('0006', 'Planux-144Hz-once-', correct, path, flags)
            with self.assertRaises(ValueError):
                self.step('confirm-panel', True)
        self.write_entry('0006', 'Planux-144Hz-once-', correct)
        with self.assertRaises(ValueError):
            self.step('confirm-panel', False)
        for name, value in [('BootCurrent', ['0005']), ('BootNext', ['0006']),
                            ('BootOrder', ['0005', '0002', '0004'])]:
            with patch.dict(self.fw.values, {name: value}), self.assertRaises(ValueError):
                self.step('confirm-panel', True)
        self.cmdline.write_text(self.base_args)
        with self.assertRaises(ValueError):
            self.step('confirm-panel', True)
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])
        self.assertEqual(U['load'](self.slot / 'meta.json')['entry'], '0005')

    def test_display_promotion_retries_only_its_own_interrupted_order_write(self):
        self.panel_trial()
        self.fw.fail = True
        with self.assertRaises(OSError):
            self.step('confirm-panel', True)
        self.fw.fail = False
        self.assertEqual(self.fw.numbers('BootOrder'), ['0006', '0005', '0004', '0002'])
        with patch.dict(self.fw.values, BootOrder=['0006', '0005', '0002', '0004']):
            with self.assertRaises(ValueError):
                self.step('confirm-panel', True)
        self.assertEqual(self.step('confirm-panel', True)['entry'], '0006')
        self.fw.fail = True
        with self.assertRaises(OSError):
            self.step('rollback-panel')
        self.fw.fail = False
        self.assertEqual(self.step('rollback-panel')['entry'], '0005')

    def test_display_inheritance_is_bound_to_the_verified_route(self):
        self.panel_trial()
        meta = self.step('confirm-panel', True)
        self.assertTrue(U['boot_arguments'](meta).endswith(' acpi_backlight=native ' + self.display_option))
        self.assertNotIn('video=', U['boot_arguments'](self.meta))
        self.assertEqual(U['inherited_panel'](meta), meta['panel'])
        changed = self.edid[:8] + bytes([1]) + self.edid[9:-1] + bytes([5])
        for path, content in ((self.panel/'edid',changed), (self.panel/'edid',self.edid[:127]),
                              (self.gpu/'device',b'0x1234'), (self.panel/'status',b'disconnected'),
                              (self.panel/'modes',b'1366x768'), (self.cmdline, self.base_args.encode())):
            with self.subTest(file=path.name):
                original = path.read_bytes()
                path.write_bytes(content)
                self.assertIsNone(U['inherited_panel'](meta))
                path.write_bytes(original)
        self.gpu.rename(self.drm/'card7/old-device')
        self.assertIsNone(U['inherited_panel'](meta))
        with self.assertRaises(ValueError):
            U['boot_arguments'](meta)

    def test_next_slot_only_inherits_the_verified_panel_option(self):
        self.panel_trial()
        previous = self.step('confirm-panel', True)
        self.cmdline.write_text(self.cmdline.read_text() + ' private_test_setting=do-not-copy')
        self.fw.values['BootCurrent'] = ['0006']

        def extract(slot, image, expected):
            (slot / 'system').mkdir()
            return dict(kernel='next')

        def create_entry(program, flag, *args):
            self.assertEqual((program, flag), ('efibootmgr', '-C'))
            self.assertEqual(args[args.index('-l')+1], nxt['loader'])
            entry = (struct.pack('<IH', 1, len(self.paths)) +
                     (args[args.index('-L')+1] + '\0').encode('utf-16le') + self.paths +
                     args[args.index('-u')+1].encode('utf-16le'))
            (self.efi / ('Boot0007'+U['Firmware'].suffix)).write_bytes(b'attr' + entry)

        with patch.dict(ENV, prepare=extract), patch.object(os, 'sync'):
            nxt = U['stage'](self.info, self.fw, None, None)
        self.assertEqual(nxt['panel'], previous['panel'])
        self.assertNotIn('panel_base', nxt)
        self.assertEqual(nxt['order'][:2], ['0006', '0005'])
        fw = object.__new__(U['Firmware'])
        fw.info = dict(self.info, disk='/dev/test', partition='1')
        self.paths = uuid.UUID(self.info['esp']).bytes_le + (nxt['loader']+'\0').encode('utf-16le')
        with patch.dict(ENV, run=create_entry):
            self.assertEqual(fw.create(nxt), '0007')
        data = self.fw.read('Boot0007')
        options = ('root=PARTUUID=' + self.info['root'] + ' rw noresume init='
                   + str(self.slot.parent / nxt['id'] / 'boot')
                   + ' acpi_backlight=native video=eDP-1:1920x1080@144')
        self.assertTrue(data.endswith(options.encode('utf-16le')))
        self.assertNotIn('private_test_setting'.encode('utf-16le'), data)
        self.assertNotIn(self.slot.name.encode('utf-16le'), data)
        (self.panel / 'edid').write_bytes(b'bad')
        with patch.dict(ENV, prepare=extract), patch.object(os, 'sync'):
            changed = U['stage'](self.info, self.fw, None, None)
        self.assertNotIn('panel', changed)
        self.assertNotIn('video=', U['boot_arguments'](changed))

    def test_pending_display_change_blocks_another_upgrade(self):
        self.panel_trial()
        self.fw.fail = True
        with self.assertRaises(OSError):
            self.step('confirm-panel', True)
        with self.assertRaises(ValueError):
            U['check_recovery'](self.info, self.fw, True, None)

    def test_reboot_into_original_can_cancel_an_interrupted_display_promotion(self):
        self.panel_trial()
        with patch.object(self.fw, 'reorder', side_effect=OSError('power loss before write')):
            with self.assertRaises(OSError):
                self.step('confirm-panel', True)
        self.fw.values['BootCurrent'] = ['0005']
        self.cmdline.write_text(self.base_args)
        try:
            result = self.step('rollback-panel')
        except ValueError as exc:
            self.fail(f'Recovery on the original boot entry failed: {exc}')
        self.assertNotIn('panel_change', result)
        self.assertNotIn('panel', result)
        self.assertEqual(result['entry'], '0005')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])

    def test_display_cannot_restore_a_replaced_firmware_entry(self):
        self.panel_trial()
        self.step('confirm-panel', True)
        self.write_entry('0005', 'Planux-', self.base_args + ' noresume')
        with self.assertRaises(ValueError):
            self.step('rollback-panel')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0006', '0005', '0004', '0002'])

    def test_recovery_choice_is_explicit_and_slot_bound(self):
        check = U['check_recovery']
        check(self.info, self.fw, True, None)
        for verified, slot in [(False, None), (True, self.slot.name), (False, self.slot.name)]:
            with self.assertRaises(ValueError):
                check(self.info, self.fw, verified, slot)
        self.info.update(active=self.slot.name, kernel='new')
        with patch.dict(ENV, STORE=self.slot.parent):
            with self.assertRaises(ValueError):
                check(self.info, self.fw, False, self.slot.name)
            kernel = self.root / f'update-{self.slot.name}.efi'
            kernel.write_text('recovery')
            self.meta.update(entry='0004', loader=rf'\EFI\Planux\{kernel.name}',
                             efi_digest=U['digest'](kernel))
            U['persist'](self.slot, self.meta, 'confirmed')
            check(self.info, self.fw, False, self.slot.name)
            with self.assertRaises(ValueError):
                check(self.info, self.fw, False, 'a' * 16)
            self.fw.values['BootCurrent'] = ['0005']
            with self.assertRaises(ValueError):
                check(self.info, self.fw, False, self.slot.name)
            self.fw.values['BootCurrent'] = ['0004']
            kernel.write_text('changed')
            with self.assertRaises(ValueError):
                check(self.info, self.fw, False, self.slot.name)

    def test_trial_confirm_rollback(self):
        self.step('trial')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004', '0002'])
        self.assertEqual(self.fw.numbers('BootNext'), ['0005'])
        with self.assertRaises(ValueError):
            self.step('confirm', True)
        self.boot()
        with self.assertRaises(ValueError):
            self.step('confirm')
        self.step('confirm', True)
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])
        self.step('rollback')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004', '0002'])
        self.assertTrue((self.slot / 'system').is_dir())

    def test_cancel_before_reboot(self):
        self.step('trial')
        self.step('rollback')
        self.assertEqual(self.fw.numbers('BootNext'), [])
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004', '0002'])

    def test_firmware_removes_obsolete_boot_option(self):
        self.step('trial')
        self.boot()
        self.fw.values['BootOrder'] = ['0004']
        with self.assertRaises(ValueError):  # Still exists, just hidden.
            self.step('confirm', True)
        self.fw.pruned = True
        self.fw.values['BootOrder'] = ['0004', '0009']
        with self.assertRaises(ValueError):  # Foreign entry added.
            self.step('confirm', True)
        self.fw.values['BootOrder'] = ['0004']
        result = self.step('confirm', True)
        self.assertEqual(result['original_order'], ['0004', '0002'])
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004'])
        self.step('rollback')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004'])

    def test_refuse_changed_recovery_loader(self):
        self.step('trial')
        self.boot()
        self.step('confirm', True)
        self.fw.fallback = lambda *a: ('entry', 'foreign')
        with self.assertRaises(ValueError):
            self.step('rollback')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0005', '0004', '0002'])

    def test_read_efi_variables_and_verify_fallback(self):
        cls = U['Firmware']
        suffix = cls.suffix
        guid = uuid.uuid4()
        root = str(uuid.uuid4())
        (self.root / ('SecureBoot' + suffix)).write_bytes(b'attr\0')
        (self.root / ('BootOrder' + suffix)).write_bytes(b'attr\x04\x00\x02\x00')
        loader = r'\EFI\Planux\linux.efi'
        efi = b'attr\x01\x00\x00\x00' + guid.bytes_le + (loader + '\0root=PARTUUID=' + root).encode('utf-16-le')
        (self.root / ('Boot0004' + suffix)).write_bytes(efi)
        (self.root / 'linux.efi').write_bytes(b'X' * 8192)
        with patch.dict(ENV, EFI=self.root):
            fw = cls(dict(esp=str(guid), root=root))
            self.assertEqual(fw.numbers('BootOrder'), ['0004', '0002'])
            self.assertEqual(fw.numbers('BootNext'), [])
            self.assertEqual(len(fw.fallback('0004', self.root)), 2)
            fw.info['root'] = str(uuid.uuid4())
            with self.assertRaises(ValueError):
                fw.fallback('0004', self.root)
            fw.info['esp'] = str(uuid.uuid4())
            with self.assertRaises(ValueError):
                fw.on_disk('0004')

    def test_reject_bad_digest_before_extraction(self):
        image = self.root / 'disk.img'
        image.write_bytes(b'not a disk')
        with self.assertRaises(ValueError):
            U['prepare'](self.slot, image, '../not-a-digest', True)
        with self.assertRaises(ValueError):
            U['layout'](image)

    def test_refind_fingerprints_selected_versioned_kernel(self):
        fw = object.__new__(U['Firmware'])
        fw.info = {'root': 'local'}
        fw.on_disk = lambda number: (r'\EFI\Planux\refind_x64.efi' + '\0').encode('utf-16-le')
        (self.root / 'refind_x64.efi').write_bytes(b'F' * 8192)
        kernel = self.root / 'linux-6.18.63-uefi-idle1.efi'
        kernel.write_bytes(b'K' * (2 << 20))
        conf = self.root / 'refind.conf'
        conf.write_text('default_selection 1\nmenuentry "Native" {\n'
                        ' loader /EFI/Planux/linux-6.18.63-uefi-idle1.efi\n'
                        ' options "root=PARTUUID=local rw noresume acpi_backlight=native"\n}\n'
                        'menuentry "Other" {\n loader /EFI/Planux/linux.efi\n'
                        ' options "root=PARTUUID=other rw"\n}\n')
        self.assertEqual(fw.fallback('0001', self.root)[-1], U['digest'](kernel))
        conf.write_text(conf.read_text().replace('selection 1', 'selection 2'))
        with self.assertRaises(ValueError):
            fw.fallback('0001', self.root)

    def test_power_loss_after_setting_next(self):
        self.fw.fail = True
        with self.assertRaises(OSError):
            self.step('trial')
        self.fw.fail = False
        self.step('rollback')
        self.assertEqual(self.fw.numbers('BootNext'), [])

    def test_power_loss_after_setting_order(self):
        self.step('trial')
        self.boot()
        self.fw.fail = True
        with self.assertRaises(OSError):
            self.step('confirm', True)
        self.fw.fail = False
        self.step('rollback')
        self.assertEqual(self.fw.numbers('BootOrder'), ['0004', '0002'])

    def test_foreign_changes_are_not_overwritten(self):
        self.step('trial')
        self.fw.values['BootNext'] = ['0002']
        with self.assertRaises(ValueError):
            self.step('rollback')
        self.assertEqual(self.fw.numbers('BootNext'), ['0002'])
        self.fw.values.update(BootNext=[], BootOrder=['0002', '0004'])
        with self.assertRaises(ValueError):
            self.step('rollback')

    def test_wrong_disk_or_modified_payload(self):
        self.info['esp'] = 'other'
        with self.assertRaises(ValueError):
            self.step('trial')
        self.info['esp'] = 'b'
        (self.system / 'bin/new').write_text('drift')
        with self.assertRaises(ValueError):
            self.step('trial')
        self.assertFalse(self.fw.numbers('BootNext'))

    def test_file_resume_only_on_confirmed_default(self):
        authorized = []
        target = dict(offset=7123456789, inode=123, size=68 << 30)
        self.meta['hibernate'] = target
        U['persist'](self.slot, self.meta, 'staged')
        def authorize(meta):
            if meta:
                self.assertEqual(self.fw.numbers('BootOrder')[0], '0005')
                self.assertEqual(self.fw.numbers('BootNext'), [])
            authorized.append(meta and meta['id'])
        with patch.dict(ENV, resume_file=lambda: target, authorize_resume=authorize,
                        verify_running_resume=lambda meta: None):
            with patch.dict(ENV, resume_file=lambda: dict(target, offset=3)):
                with self.assertRaises(ValueError):
                    self.step('trial')
                self.assertFalse(self.fw.numbers('BootNext'))
            self.step('trial')
            self.assertEqual(authorized, [None])
            self.boot()
            with patch.dict(ENV, verify_running_resume=lambda meta: U['require'](False, 'missing swap')):
                with self.assertRaises(ValueError):
                    self.step('confirm', True)
                self.assertEqual(self.fw.numbers('BootOrder')[0], '0004')
                self.assertEqual(authorized, [None])
            self.step('confirm', True)
            self.assertEqual(authorized[-1], self.slot.name)
            self.step('rollback')
            self.assertIsNone(authorized[-1])

    def test_resume_target_and_memory_size(self):
        self.assertEqual(U['resume_size'](65483012 << 10), 68 << 30)
        self.assertEqual(U['resume_size'](16 << 30), 20 << 30)
        self.assertEqual(U['resume_options'](self.meta), ['noresume'])
        root = str(uuid.uuid4())
        self.assertEqual(U['resume_options'](dict(root=root, hibernate=dict(offset=2211111111))),
                         ['resume=PARTUUID=' + root, 'resume_offset=2211111111', 'resumewait'])
        for offset in (True, 0, -1, '123 debug', 1 << 64):
            with self.assertRaises(ValueError):
                U['resume_options'](dict(root=root, hibernate=dict(offset=offset)))

    @unittest.skipUnless(os.environ.get('PLANUX_TEST_MOUNTS') == '1', 'requires unshare -Urm')
    def test_ext4_resume_file_and_init(self):
        # Use the build directory's ext4 mapping, never the actual system
        # swap path. The C test also intercepts swapon and all absolute I/O.
        with tempfile.TemporaryDirectory(dir=Path.cwd()) as tmp:
            work = Path(tmp)
            store = work / '.planux-hibernate'
            with patch.dict(ENV, HIBERNATE=store, resume_size=lambda _: 16 << 20):
                target = U['prepare_resume'](None)
                path = store / 'swap'
                self.assertEqual(target['size'], 16 << 20)
                self.assertGreater(target['offset'], 0)
                self.assertEqual(U['prepare_resume'](target), target)
                self.assertEqual(U['prepare_resume'](None), target)
                self.assertFalse((store / 'confirmed').exists())
                U['authorize_resume'](dict(self.meta, hibernate=target))
                marker = store / 'confirmed'
                self.assertEqual(marker.read_text().split(), [self.slot.name, str(target['offset']),
                                 str(target['inode']), str(target['size'])])
                test = TOOL.parents[1] / 'tests/hibernate-file.c'
                subprocess.run(['cc', '-std=c11', '-D_GNU_SOURCE', '-O2', '-Wall', '-Wextra', '-Werror',
                                '-Wl,--wrap=open,--wrap=fopen,--wrap=swapon,--wrap=lstat',
                                str(test), '-o', str(work / 'check')], check=True)
                subprocess.run([str(work / 'check'), str(target['offset'])], cwd=work, check=True)
                U['authorize_resume'](None)
                self.assertFalse(marker.exists())
                path.chmod(0o644)
                with self.assertRaises(ValueError):
                    U['resume_file']()
                path.chmod(0o600)
                old = store / 'saved'
                path.rename(old)
                path.symlink_to(old)
                with self.assertRaises(OSError):
                    U['prepare_resume'](None)
                path.unlink()
                path.write_text('unrelated')
                with self.assertRaises(ValueError):
                    U['prepare_resume'](None)
                self.assertEqual(path.read_text(), 'unrelated')

    def test_identity_mapping(self):
        maps, additions = U['identities'](self.root / 'etc', self.system / 'etc')
        self.assertEqual((maps[0][109], maps[1][115]), (108, 114))
        self.assertNotIn(additions['passwd'], (0, 107, 108))
        with (self.system / 'etc/passwd').open('a') as f:
            f.write('other:x:200:200:other:/:/bin/false\n')
        with self.assertRaises(ValueError):
            U['identities'](self.root / 'etc', self.system / 'etc')

    def test_differences_skip_shared_data(self):
        (self.root / 'usr/local/private').write_text('not a system file')
        (self.root / 'usr/original').write_text('old')
        (self.system / 'usr/new').write_text('new')
        (self.root / 'bin/x').write_text('first')
        (self.system / 'bin/x').write_text('other')
        self.assertEqual(U['differences'](self.root, self.system),
                         dict(added=['usr/new'], previous_only=['usr/original'],
                              changed=['bin/x'], unreadable=[]))

    def state(self):
        self.meta['phase'] = 'trial'
        return U['snapshot_state'](self.slot, self.root, self.meta)

    def test_local_state_and_repeat(self):
        state = self.state()
        self.assertEqual((state / 'etc/secret').read_text(), 'private')
        self.assertEqual((state / 'etc/inputrc').read_text(), 'new defaults')
        self.assertEqual((state / 'etc/shadow').stat().st_mode & 0o777, 0o600)
        self.assertIn('planux:local:', (state / 'etc/shadow').read_text())
        self.assertIn('plaos-display:!', (state / 'etc/shadow').read_text())
        self.assertNotIn('plaos-display', (self.root / 'etc/shadow').read_text())
        (state / 'var/db').write_text('new')
        self.assertEqual((self.state() / 'etc/sym').read_text(), 'new')
        self.assertEqual((self.root / 'var/db').read_text(), 'old')

    def test_snapshot_refuses_new_identity(self):
        with (self.root / 'etc/group').open('a') as f:
            f.write('taken:x:999:\n')
        with self.assertRaises(ValueError):
            self.state()
        self.assertFalse((self.slot / 'state').exists())

    def test_interrupted_snapshot(self):
        with patch.dict(ENV, snapshot=lambda *args: (_ for _ in ()).throw(OSError('ENOSPC'))):
            with self.assertRaises(OSError):
                self.state()
        self.assertFalse((self.slot / 'state').exists())
        self.assertEqual((self.state() / 'var/db').read_text(), 'old')

    def test_reject_symlink_import(self):
        (self.root / 'etc/plaagent').symlink_to(self.root / 'var')
        (self.system / 'etc/plaagent/skills/plaos-computer-use').mkdir(parents=True)
        with self.assertRaises(ValueError):
            self.state()
        self.assertFalse((self.root / 'var/skills').exists())

    @unittest.skipUnless(os.environ.get('PLANUX_TEST_MOUNTS') == '1', 'requires unshare -Urm')
    def test_real_mount_and_unmount(self):
        self.state()
        for p in ('home', 'data', 'root', 'opt', 'usr/local'):
            (self.root / p).mkdir(exist_ok=True)
            (self.root / p / 'file').write_text('original')
        (self.system / 'usr/version').write_text('trial')
        try:
            U['activate'](self.slot, self.root)
            self.assertEqual((self.root / 'usr/version').read_text(), 'trial')
            for p in ('home', 'data', 'root', 'opt', 'usr/local'):
                f = self.root / p / 'file'
                self.assertEqual(f.read_text(), 'original')
                f.write_text('post-upgrade')
            (self.root / 'var/db').write_text('trial edits')
        finally:
            for name in ('usr/local', 'var', 'etc', *reversed(U['SYSTEM'])):
                if os.path.ismount(self.root / name) or any(m[0] == str(self.root / name) for m in U['mounts']()):
                    U['run']('umount', self.root / name)
        self.assertFalse((self.root / 'usr/version').exists())
        self.assertEqual((self.root / 'var/db').read_text(), 'old')
        self.assertEqual((self.slot / 'state/var/db').read_text(), 'trial edits')
        for p in ('home', 'data', 'root', 'opt', 'usr/local'):
            self.assertEqual((self.root / p / 'file').read_text(), 'post-upgrade')


if __name__ == '__main__':
    unittest.main()
