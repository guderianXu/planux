"""Run the real libfdisk planner against anonymous memory, without a block device."""
import os
import struct
import subprocess
import sys
import uuid
import zlib

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
import installer

# Sparse test data with GPT entries in slots 1, 3 and 4. The first is retained.
fd = os.memfd_create("planux-gpt-test")
unit = installer.MIB // 512
count = 32768 * unit
os.ftruncate(fd, count * 512)
mbr = bytearray(512)
mbr[450] = 0xee
struct.pack_into("<II", mbr, 454, 1, count - 1)
mbr[510:] = b"\x55\xaa"
os.pwrite(fd, mbr, 0)
disk_id = uuid.uuid4()
entries = bytearray(16384)
parts = {}
for slot, start, length in [(1, 1, 255), (3, 256, 1024), (4, 1280, 8192)]:
    uid = uuid.uuid4()
    parts[slot] = [str(slot), str(uid), str(start * unit), str(length * unit)]
    struct.pack_into("<16s16sQQQ", entries, 128 * (slot - 1), uuid.UUID(installer.ROOT_TYPE).bytes_le,
                     uid.bytes_le, start * unit, (start + length) * unit - 1, 0)

for start, backup, offset in [(1, count - 1, 2), (count - 1, 1, count - 33)]:
    header = bytearray(struct.pack("<8sIIIIQQQQ16sQIII", b"EFI PART", 65536, 92, 0, 0, start, backup,
                                   34, count - 34, disk_id.bytes_le, offset, 128, 128, zlib.crc32(entries)))
    struct.pack_into("<I", header, 16, zlib.crc32(header))
    os.pwrite(fd, header, start * 512)
    os.pwrite(fd, entries, offset * 512)


def metadata():
    return os.pread(fd, 34 * 512, 0), os.pread(fd, 33 * 512, (count - 33) * 512)


before = metadata()
plan = ["--check", "1", "512", str(disk_id), str(256 * unit), str(12288 * unit),
        str(uuid.uuid4()), str(uuid.uuid4())]


def check(args, expected):
    result = subprocess.run([*sys.argv[1:], *args], stdin=fd)
    assert result.returncode == expected, (args, result.returncode)
    assert metadata() == before


check(plan + parts[3] + parts[4], 0)
check(plan + parts[3], 1)  # Would overlap a retained partition.
check(plan + parts[3] + parts[4][:-1] + ["123"], 1)
check(plan + parts[3] + parts[3], 1)
check(plan[:3] + [str(uuid.uuid4())] + plan[4:] + parts[3] + parts[4], 1)
os.close(fd)
print("GPT dry-run, overlap, identity and preservation checks passed")
