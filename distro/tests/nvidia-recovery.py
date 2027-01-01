"""Isolated boot recovery checks. No modesetting, driver changes or real PCI writes."""
import errno
from pathlib import Path
import runpy
from tempfile import TemporaryDirectory
from unittest.mock import Mock, patch

module = runpy.run_path(str(Path(__file__).resolve().parents[1] / 'tools/planux-gpu-recover'))
boot = module['boot_recovery']
g = boot.__globals__
dma, fifo = g['DMA_FAILURE'], g['FIFO_FAILURE']


def scenario(folder, log, scores, *, board='FX507VV', seat=False, fail=False):
    gpu = folder / 'gpu'
    (gpu / 'driver').mkdir(parents=True, exist_ok=True)
    marker = folder / 'attempt'
    probe = Mock(side_effect=scores)
    reload = Mock(side_effect=RuntimeError('busy') if fail else None)
    def fake_path(path):
        assert path == '/run/seatd.sock'
        return Mock(exists=lambda: seat)
    with patch.dict(g, GPU=gpu, BOOT_MARKER=marker, Path=fake_path,
                    read=lambda path: board if 'board_name' in path else '0',
                    probe=probe, identify=lambda: 'card1', reload_driver=reload), \
            patch('os.geteuid', return_value=0), patch('subprocess.check_output', return_value=log):
        try:
            boot()
        except RuntimeError as e:
            assert (seat and 'seat' in str(e)) or (fail and str(e) == 'busy'), e
        else:
            assert not (seat or fail)
    return probe.call_count, reload.call_count


with TemporaryDirectory() as tmp:
    folder = Path(tmp)
    fault = dma + b'\n' + fifo
    for log in (b'', dma, fifo):
        assert scenario(folder, log, []) == (0, 0)
    assert scenario(folder, fault, [], board='other') == (0, 0)
    assert scenario(folder, fault, [3]) == (1, 0)
    assert scenario(folder, fault, [0, 1]) == (2, 0)
    assert scenario(folder, fault, [0, 0], seat=True) == (2, 0)
    assert scenario(folder, fault, [0, 0, 3]) == (3, 1)
    assert scenario(folder, fault, []) == (0, 0)
    (folder / 'attempt').unlink()
    assert scenario(folder, fault, [0, 0], fail=True) == (2, 1)
    assert scenario(folder, fault, []) == (0, 0)


class Method:
    def __init__(self):
        self.writes = []

    def read_text(self):
        return 'flr' if self.writes else 'flr bus'

    def write_text(self, text):
        self.writes.append(text.strip())
        if text.strip() == 'flr bus':
            raise OSError(errno.EINVAL, 'bus reset no longer supported')


with TemporaryDirectory() as tmp:
    methods = Method()
    device = Mock()
    device.__truediv__ = Mock(side_effect=lambda name: methods if name == 'reset_method'
                               else Path(tmp) / name)
    with patch.dict(g, GPU=device, read=lambda path: path.read_text().strip()):
        module['reset_gpu']()
    assert (Path(tmp) / 'reset').read_text() == '1\n'
    assert methods.writes == ['flr', 'flr bus', 'default']
print('Boot fault gating, active seat, one-shot reset and kernel method restoration passed')
