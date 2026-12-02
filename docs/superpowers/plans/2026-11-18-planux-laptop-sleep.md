# Planux laptop sleep implementation plan

Use the existing Linux suspend and hibernation interfaces with a Planux C
policy process. An ACPI lid close requests suspend, a lid open may wake
the machine through firmware, and a wake timer checks the closed-lid
deadline and battery. Use two hours and eight percent as defaults. Apply
the same inactivity limit to physical keyboard and pointer input while awake.

1. Enable kernel hibernation and the PC RTC. Activate only the dedicated
   swap partition named by the kernel's early resume path. Provide a
   manual hibernate command and verify it survives a fresh QEMU process.
2. Add input and battery handling to Planux and recheck state after waking.
   Fall back to a disk snapshot followed by suspend if an RTC wake timer
   is unavailable and the kernel supports that mode.
3. Give the hibernation VM a private persistent system/data/swap set and
   pinned kernel. Verify normal suspend, timed transition to disk, recovery,
   and a normal boot when there is no hibernation image.

Physical lid wake and device recovery depend on the target laptop's ACPI
firmware and require testing on that laptop.

## Safe sleep follow-up

Use the kernel's hybrid sleep mode whenever the configured resume swap
is active. Write the recovery image before entering memory sleep. Keep
the existing timer and battery policy for switching to disk-only
hibernation. Read a kernel restore counter around the hybrid transition
so a disk restore can return to the session even after the original
sleep deadline. Verify early wake, a timed transition, and a forced
power loss while QEMU is still in memory sleep.
