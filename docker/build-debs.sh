#!/bin/sh
# Build and verify the cleancut .deb package for the container's native
# architecture, inside the cleancut-deb-builder container (see
# `make docker-deb`, which runs this once for amd64 and once for arm64).
#
# The source tree is mounted read-only at /src and the artifacts are
# written to /out. HOST_UID/HOST_GID (optional) are used to chown the
# artifacts back to the invoking user.
set -eu

SRC=/src
WORK=/build/cleancut
OUT=/out

rm -rf "$WORK"
mkdir -p "$WORK" "$OUT"
cp -a "$SRC/." "$WORK/"
cd "$WORK"

VERSION="$(cat VERSION)"
ARCH="$(dpkg-architecture -qDEB_HOST_ARCH)"

echo "==> Building ${ARCH} package"
dpkg-buildpackage -us -uc -b

echo "==> Lintian"
# bad-distribution-in-changes-file is Ubuntu-lintian-only: it flags the
# Debian 'unstable' suite used in debian/changelog. The tag does not exist
# on Debian's lintian, so it is safe to suppress here.
lintian --fail-on error \
    --suppress-tags bad-distribution-in-changes-file \
    ../*.changes

echo "==> Installing the package and running the test suite"
dpkg -i "../cleancut_${VERSION}_${ARCH}.deb"
cleancut --version
cleancut --selftest
BIN="$(command -v cleancut)" tests/run_tests.sh

echo "==> Package contents"
dpkg -c "../cleancut_${VERSION}_${ARCH}.deb"

echo "==> Collecting artifacts into $OUT"
cp "../cleancut_${VERSION}_${ARCH}.deb" "$OUT/"
if [ -n "${HOST_UID:-}" ]; then
    chown -R "${HOST_UID}:${HOST_GID:-$HOST_UID}" "$OUT"
fi

echo "==> Done (${ARCH})."
