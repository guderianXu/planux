# Planux desktop conventions

Planux follows the Plaos [window and application menu convention](docs/desktop-conventions.md).
Apply it to built-in, first-party and bundled third-party desktop applications.
Use the shared Plaos controls and menu model when the application can use them.
For other toolkits, prefer the session theme or a supported window and menu
protocol. Adapt self-drawn controls at the integration boundary when necessary.

## System images

Only build, rebuild, package, or modify a Planux system image when the user
explicitly requests a system image build. This includes command-line,
desktop, root filesystem, and UEFI disk images. For routine development
and verification, use checks and tests that leave system images untouched.
