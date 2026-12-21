# Planux App Runtime

Desktop launchers use a process-local service. The default path replaces the
launcher with the application using exec. It preserves argument boundaries,
working directory, PID and exit status. It does not modify the desktop session.

- Keep using /usr/libexec/planux-qt-run for standalone Qt Quick applications.
  The wrapper delegates to /usr/libexec/planux-app-run qt.
- For other applications use /usr/libexec/planux-app-run TOOLKIT /absolute/program
  followed by the original arguments. Supported profiles are gtk, webkitgtk,
  tauri, electron, plafox and placode. The last two handle private libraries
  and editor CLI arguments respectively.
- The plaverge desktop entry and command use the tauri wrapper. Starting the upstream
  /usr/bin/clash-verge ELF directly bypasses the wrapper.

## Per-invocation settings

PLANUX_APP_DISPLAY defaults to auto, preserving toolkit settings and allowing
headless CLI use. wayland requires WAYLAND_DISPLAY. xwayland requires DISPLAY
and selects the X11 client backend. Neither starts a display server.
PLANUX_APP_TRACE=1 prints the requested settings without application arguments.

PLANUX_APP_RENDERER accepts auto, vulkan, opengl and software. Qt also accepts
the higher priority PLANUX_QT_RENDERER. On Wayland Qt auto probes Vulkan then
EGL before falling back to software. Existing Qt overrides take priority in
auto mode. Explicit Wayland GPU requests fail with 69 when probing fails.
On X11 Qt can request OpenGL or software without a Wayland probe.
Use PLANUX_QT_TRACE=1 for the selected Qt backend and probe details.

Other profiles use toolkit defaults in auto mode. Software mode requests Mesa
software rendering, disables Electron GPU acceleration and disables WebKitGTK
compositing in the relevant profiles. OpenGL configures the WSLg Mesa environment
when available and requests ANGLE GL in Electron. GTK 3, WebKitGTK and Plafox
control their own compositor. A driver setting cannot guarantee their backend.
Explicit Vulkan requests outside Qt Wayland return 69. Invalid options return 64.
On WSLg the non-Qt profiles remove the shell's private Qt directory and share
the Mesa library paths. WebKitGTK, Tauri and Plafox honor the WSLg DMA-BUF workaround.

Plafox prefers Wayland when a Wayland display is available. In auto mode it
respects MOZ_ENABLE_WAYLAND and a requested GDK backend. Hardware WebRender
and video decoding remain subject to Gecko's driver checks. Software mode
selects software WebRender and disables DMA-BUF and hardware decoding for
that invocation. Check the compositor and hardware video decoding status in
about:support, then verify the decoder during playback.

## Optional startup supervision

Use only for a foreground program that implements readiness. For example,

    /usr/libexec/planux-app-watch --timeout 15 --retry-safe gtk /usr/libexec/example

The app writes one ASCII 1 byte to the inherited PLANUX_APP_READY_FD when
initialized, before processing user actions, then closes it. Keep the descriptor
out of child processes. The default deadline is 15 seconds (range 1 to 300).
The watcher owns a new process group and forwards TERM, INT and HUP.
Timeout kills that group and returns 124. Once ready there is no lifetime limit.
Only use --retry-safe when initialization can safely repeat. It permits one
retry on SIGSEGV, SIGABRT, SIGBUS, SIGILL or SIGFPE before readiness.
Normal errors, timeouts and failures after readiness never retry. Qt rejects
--retry-safe. Existing launchers use exec without a watcher because they do
not implement this handshake. The watcher requires Python 3 on the desktop.

Run bash tests/app-runtime.sh and bash tests/qt-renderer.sh from distro.
These use fixtures. Verify actual devices and rendered windows separately.

## Profiles and diagnostics

The desktop installs profiles under /usr/share/planux/runtime. The runner
reads defaults/FAMILY.conf then applications/BASENAME.conf, then applies
per-invocation settings. The family is qt, gtk (including Plafox), electron
(including Placode) or webkitgtk (including Tauri). BASENAME comes from the
real executable, for example clash-verge or plaagent. Use one exact key=value
pair per line. Empty lines and lines starting with # are ignored. Unknown
settings fail with 64. Files are never evaluated as shell commands.

    Display=auto
    Renderer=auto
    IsolateQtLibraries=true
    WSLDisableDMABuf=true

Display and Renderer accept the same values as the environment variables.
The booleans accept true or false. Isolation applies to non-Qt apps and
removes the private Plaos Qt path. WSLDisableDMABuf controls DMA-BUF in
the WSLg profiles above. Software mode still disables DMA-BUF. Readiness
and retries require explicit watcher arguments and a cooperating program.

    planux-runtime doctor
    planux-runtime gpu
    planux-runtime inspect plaverge

Doctor checks local display sockets, probes hardware on Wayland and checks
the four bundled apps. A missing app, bad profile, unresolved ELF dependency
or no reachable display returns nonzero. Software fallback is a warning.
Inspect accepts plaverge (also clash-verge), plafox, placode or plaagent. It reports requested
settings and checks startup dependencies with the system loader. This cannot
detect optional plugins loaded later or prove a window appeared.
GPU runs both probes and succeeds if at least one passes. The WSLg session
prefers bundled probes and driver manifests when present. Without those
files the runtime uses system probes and requests D3D12 for EGL on WSL.
Native sessions do not receive WSL library paths.
