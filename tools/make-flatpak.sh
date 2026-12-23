#!/bin/bash
# Builds the Flatpak, installs it for the current user, and writes the bundle
# osca_emu-<version>_<arch>.flatpak (version from CMakeLists.txt, arch as in Debian: amd64, arm64).
# Needs: flatpak install --user flathub org.flatpak.Builder org.freedesktop.Sdk//26.08
set -euo pipefail
cd "$(dirname "$0")/.."

version=$(sed -n 's/^project(osca_emu VERSION \([0-9.]*\).*/\1/p' CMakeLists.txt)
[ -n "$version" ] || { echo "no version in CMakeLists.txt" >&2; exit 1; }
case "$(flatpak --default-arch)" in
    x86_64) arch=amd64 ;;
    aarch64) arch=arm64 ;;
    *) arch=$(flatpak --default-arch) ;;
esac
bundle="osca_emu-${version}_${arch}.flatpak"

# --filesystem: the project may be on a disk that Flatpaks don't see (/var/...)
flatpak run --filesystem="$PWD" --cwd="$PWD" org.flatpak.Builder --user --install --force-clean build-flatpak packaging/io.github.osca_emu.yml
flatpak build-bundle ~/.local/share/flatpak/repo "$bundle" io.github.osca_emu
echo "$bundle"
