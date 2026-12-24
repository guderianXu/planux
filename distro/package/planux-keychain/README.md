# Planux Keychain — experimental, test credentials only

`BR2_PACKAGE_PLANUX_KEYCHAIN=y` installs the foreground service and selects the
native backend in the Planux PlaAgent build. Reconfigure the client when
changing this option. Other builds keep their existing credential stores.
No import from other providers, provider fallback or Secret Service endpoint.

1. In the user session run `planux-keychain init` once. Choose a distinct,
   long passphrase (12–510 bytes); there is no recovery mechanism.
2. Start PlaAgent while the keychain is open. Cloud login uses its default
   slot. Ctrl+C or `planux-keychain lock` ends the service; this does not
   revoke existing cloud sessions or clear secrets already read by clients.
3. Run `planux-keychain unlock` before launching PlaAgent next time. When
   stopped, `planux-keychain passwd` verifies the old passphrase and rewrites
   the collection with a fresh salt and new passphrase. This is separate from
   the system password; old backups remain readable with the old passphrase.

`~/.planux-keychain/cloud.v1` retains the original filename. After successful
verification PK01 is automatically upgraded in place to PK02 (not readable by
older services), preserving the original PlaAgent default slot. Header: magic,
16-byte salt, 12-byte nonce, 16-byte tag. OpenSSL scrypt (N=65536, r=8, p=1)
derives the AES-256-GCM key. Magic and salt are authenticated. Encrypted
collection: up to 64 KiB including headers. Entries: app byte (1 PlaAgent,
2 PlaDesk), account length byte, big-endian uint16 value length, account
bytes and 1–16384 value bytes. No rollback protection or secure erase of history.

SOCK_SEQPACKET under XDG_RUNTIME_DIR: P probe, S + bytes store, G get,
D delete (default slot). Lowercase s/g/d insert a nonzero one-byte account
length and opaque account ID after the opcode. Reply + with optional value,
- on error. UID and executable inode determine the namespace, not the packet.
PlaDesk has a reserved namespace; only PlaAgent is wired into an application.
**Trust boundary is the desktop UID**: this static policy does not isolate
hostile same-user code, injected libraries or a substituted local server.

The service exits after 15 minutes without a successful credential operation.
Probes and failed requests do not renew the deadline. CLOCK_BOOTTIME counts
suspend time; expiry is checked before serving requests after resume. This
is not a guarantee of erasure before suspend. Unlock again to resume access.

Any same-user process may send L to revoke access. Native lock and seat loss
send L without waiting so an unavailable keychain cannot block screen locking.
Normal desktop runner exit requests a lock with bounded acknowledgement.
Best effort only: no guarantee on crashes, saturation, or concurrent startup.
No PAM automatic unlock, system password synchronization or sudo integration.
Keep opt-in pending lifecycle, identity and recovery review.

Run `python3 distro/tests/keychain.py` from the repository root as a normal
user. Tests compile a separate client and service in a temporary directory.
