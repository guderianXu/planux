# Keep the toolchain and published desktop in sync across the two builders.
iris=${PLANUX_DESKTOP_INTEL_IRIS:-0}
case $iris in
  0) iris_suffix= ;;
  1) iris_suffix=-iris ;;
  *) echo 'PLANUX_DESKTOP_INTEL_IRIS must be 0 or 1.' >&2; exit 2 ;;
esac
desktop_sway=${PLANUX_DESKTOP_SWAY:-1}
case $desktop_sway in
  1) session_suffix=; desktop_app_checks=() ;;
  0) session_suffix=-no-sway; desktop_app_checks=(--without-sway) ;;
  *) echo 'PLANUX_DESKTOP_SWAY must be 0 or 1.' >&2; exit 2 ;;
esac
# Isolate target trees so an old recovery installation cannot leak into Plaos.
desktop_output="output-desktop-glibc${iris_suffix}${session_suffix}-nvidia-only"
uefi_output=output-uefi-glibc-nvidia-only
desktop_release="desktop${iris_suffix}${session_suffix}-nvidia-0.2"
