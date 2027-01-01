# Planux Keychain

The Planux build of PlaDesk selects `BR2_PACKAGE_PLANUX_KEYCHAIN` and uses
`PlanuxKeychain.h` via `REMOTE_PLANUX_DESKTOP`. Other Linux builds retain
libsecret. PlaAgent opt-in is separate (`BR2_PACKAGE_PLANUX_KEYCHAIN_PLAAGENT`);
enabling PlaDesk does not migrate or switch PlaAgent credentials. No implicit
provider fallback or Secret Service endpoint.

1. Log into the native Planux desktop. After PAM and account checks, the
   greeter launches the service without privileges. The login secret is sent
   over a private inherited socket, never via argv, environment or PlaDesk.
   The first login creates a collection protected by the login password;
   use a strong login password. Existing collections are never reset on failure.
2. Check **记住密码** in PlaDesk and connect successfully. Next time select
   the saved connection and leave the password blank. If an older collection
   uses a different password, **恢复密码访问** or `planux-keychain open` lets
   you supply the original passphrase to a system dialog. This also applies
   after changing the login password: there is no automatic password rotation.
   There is no password reset for encrypted data. Locking does not terminate
   RDP or revoke credentials already read by a client.
3. CLI alternatives: `planux-keychain init` or `planux-keychain unlock` run in
   the foreground. Ctrl+C or `planux-keychain lock` ends the service. While
   stopped, `planux-keychain passwd` verifies the old passphrase and rewrites
   the collection with a fresh salt and new passphrase. Old backups remain
   readable with the old passphrase.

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
PlaDesk uses service + NUL + opaque profile ID, and validates connection
identity inside the encrypted payload. A missing PlaDesk read returns `?`;
a failed read or write never counts as proof of absence.
**Trust boundary is the desktop UID**: this static policy does not isolate
hostile same-user code, injected libraries or a substituted local server.

The internal `login` mode accepts no credential operations until the native
compositor sends T and keeps that socket open (60-second startup deadline).
`resume` receives its private socket only after successful PAM authentication
and a current lock epoch. Both modes follow the lifetime of the compositor
connection rather than an idle timer. A missing service never blocks login.

A manually opened service exits after 15 minutes without a successful credential operation.
Probes and failed requests do not renew the deadline. CLOCK_BOOTTIME counts
suspend time; expiry is checked before serving requests after resume. This
is not a guarantee of erasure before suspend. Unlock again to resume access.

Any same-user process may send L to revoke access. Native lock and seat loss
send L without waiting so an unavailable keychain cannot block screen locking.
Normal desktop runner exit requests a lock with bounded acknowledgement.
Best effort only: no guarantee on crashes, saturation, or concurrent startup.
No remote login, sudo or non-password authentication integration.
This is not a sandbox against other code running as the same desktop user.

Run `python3 distro/tests/keychain.py` from the repository root as a normal
user. Tests compile a separate client and service in a temporary directory.

To include the native PlaDesk backend, configure `3rdparty/pladesk` with
`-DREMOTE_PASSWORD_TESTS_ONLY=ON -DREMOTE_PLANUX_DESKTOP=ON` and
`-DPLANUX_QT_COMMON_DIR` pointing to the absolute `distro/qt-common` directory.
Build `remote_password_session_tests` and pass its path as the sole argument
of `python3 distro/tests/keychain.py`. The private dialog endpoint is simulated;
the service and the PlaDesk credential store are real.
