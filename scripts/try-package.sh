#!/usr/bin/env bash
# try-package.sh — Install a guider .deb on a clean Debian and check that it starts.
#
# Usage: scripts/try-package.sh FILE.deb VERSION
#
# Run it as root in a fresh debian:trixie container; it installs packages. The Release
# workflow does that with every package it builds. To try one that build-deb.sh made:
#
#   docker run --rm -v "$PWD/..:/build:ro" debian:trixie \
#     bash /build/openastro-guider/scripts/try-package.sh \
#     /build/openastro-guider-X.Y.Z-arm64.deb X.Y.Z
set -euo pipefail

die() { echo "ERROR: $*" >&2; exit 1; }
[[ $# == 2 ]] || die "usage: $0 FILE.deb VERSION"
deb="$(realpath "$1")"
version="$2"

# apt.openastro.net looks at the same three.
facts="$(dpkg-deb -f "${deb}" Package) $(dpkg-deb -f "${deb}" Version) $(dpkg-deb -f "${deb}" Architecture)"
[[ "${facts}" == "openastro-guider ${version} arm64" ]] \
  || die "the package says it is '${facts}', not 'openastro-guider ${version} arm64'"

export DEBIAN_FRONTEND=noninteractive
apt-get update
apt-get install -y --no-install-recommends "${deb}"

echo "==> Shared libraries"
libs="$(ldd /usr/bin/openastro-guider.bin)"
echo "${libs}"
[[ "${libs}" != *'not found'* ]] || die "openastro-guider.bin has unresolved shared libraries"

echo "==> Start"
# As its service user, from its state folder, like the systemd unit. Every new
# connection to the JSON-RPC port gets a Version event first.
cd /var/lib/openastro-guider
runuser -u openastro-guider -- env HOME="${PWD}" /usr/bin/openastro-guider &
hello=""
for _ in {1..30}; do
  sleep 1
  hello="$(timeout 5 bash -c 'exec 3<> /dev/tcp/127.0.0.1/4400 && head -n 1 <&3' 2> /dev/null)" && break
done
echo "The guider said: ${hello}"
[[ "${hello}" == *"\"PHDVersion\":\"${version}\""* ]] \
  || die "the guider did not answer as version ${version} on port 4400"
