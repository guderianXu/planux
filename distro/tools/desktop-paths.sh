# Keep the toolchain and published desktop in sync across the two builders.
iris=${PLANUX_DESKTOP_INTEL_IRIS:-0}
case $iris in
  0) iris_suffix= ;;
  1) iris_suffix=-iris ;;
  *) echo 'PLANUX_DESKTOP_INTEL_IRIS must be 0 or 1.' >&2; exit 2 ;;
esac
# Isolate target trees so retired compositor packages cannot leak into Plaos.
desktop_output="output-desktop-glibc${iris_suffix}-plaos-login-nvidia-only"
uefi_output=output-uefi-glibc-nvidia-only
desktop_release="desktop${iris_suffix}-nvidia-0.2"
