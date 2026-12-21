"""Install one plain Ed25519 public key, stripping its optional comment."""
import base64
from pathlib import Path
import sys


def public_key(data):
    fields = data.strip().split(None, 2)
    if len(data.strip().splitlines()) != 1 or len(fields) < 2 or fields[0] != b"ssh-ed25519":
        raise ValueError("Expected one OpenSSH Ed25519 public key without key options")
    blob = base64.b64decode(fields[1], validate=True)
    if len(blob) != 51 or not blob.startswith(b"\x00\x00\x00\x0bssh-ed25519\x00\x00\x00\x20"):
        raise ValueError("Invalid Ed25519 public key")
    return b"ssh-ed25519 " + base64.b64encode(blob) + b"\n"


if __name__ == "__main__":
    source, target = sys.argv[1:]
    dest = Path(target)
    dest.parent.mkdir(parents=True, exist_ok=True)
    if not source or not Path(source).exists():
        dest.unlink(missing_ok=True)
    else:
        key = public_key(Path(source).read_bytes())
        dest.write_bytes(key)
        dest.chmod(0o644)
