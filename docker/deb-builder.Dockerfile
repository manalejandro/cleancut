# Reproducible .deb build environment for cleancut.
#
# Used by `make docker-deb`; mirrors what the GitHub Actions release
# workflow does (Ubuntu 24.04 + debhelper 13). The image is built once per
# architecture (amd64 natively, arm64 through Docker's qemu emulation), so
# dpkg-buildpackage always runs natively inside the container and no cross
# toolchain or dpkg-shlibdeps workarounds are needed.
#
# This is a build-only image: it runs dpkg-buildpackage as root and never
# runs as a service.
FROM ubuntu:24.04

RUN apt-get update \
    && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        build-essential \
        debhelper \
        dpkg-dev \
        lintian \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /build
