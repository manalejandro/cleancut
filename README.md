# cleancut

> Clean duplicate, truncated and partial files out of your downloads folder —
> safely, with dry-run and trash support. Written in plain C, zero dependencies.

[![CI](https://github.com/manalejandro/cleancut/actions/workflows/ci.yml/badge.svg)](https://github.com/manalejandro/cleancut/actions/workflows/ci.yml)
[![Release](https://img.shields.io/github/v/release/manalejandro/cleancut)](https://github.com/manalejandro/cleancut/releases)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

Your `~/Downloads` folder accumulates three kinds of junk: re-downloaded
files (`report (1).pdf`), interrupted downloads that never finished
(`setup.exe.crdownload`), and half-written copies of files you later
downloaded again. `cleancut` finds and removes all three, keeping the
largest (or newest) copy of everything.

## Detection is content-based, not name-based

| Class | Rule | What is kept |
|---|---|---|
| **duplicate** | Byte-identical content (same size + same SHA-256), whatever the names — `file (1).pdf` copies included | One per group, per `--keep` |
| **truncated** | *Any* file whose whole content is a strict byte prefix of a larger file — regardless of name or extension | The larger file, **always** (no data can be lost) |
| **partial** | Name ends in a known interrupted-download extension: `.crdownload`, `.part`, `.part.meta`, `.partial`, `.aria2`, `.!qB`, `.!ut`, `.!bt`, `.opdownload`, `.deskpart`, `.pdown`, `.fcdt`, `.download` | Nothing — but only if idle for `--min-age` (default 5 min), so active downloads are safe |

Safety properties baked in:

- Symlinks are never followed nor deleted.
- Hardlinked names (same inode) are left untouched — deleting them frees nothing.
- Empty (0-byte) files are never treated as duplicates of each other.
- Truncated copies modified within the last `--min-age` seconds are skipped
  (they may still be downloading).
- Prefix comparisons are pre-filtered by a SHA-256 of the first 4 KiB and
  duplicate hashing only happens between same-size files, so scanning large
  trees is cheap.

## Install

### From a release `.deb` (Debian / Ubuntu)

Download `cleancut_<version>_amd64.deb` (or `_arm64.deb`) from the
[latest release](https://github.com/manalejandro/cleancut/releases) and:

```sh
sha256sum -c cleancut-<version>-sha256sums.txt   # optional, verify checksums
sudo dpkg -i cleancut_<version>_amd64.deb
```

### From source

```sh
make                    # build ./cleancut
sudo make install       # install to /usr/local (PREFIX=/usr to override)
```

Requires only a C11 compiler and libc. `make test` runs the integration
suite; `./cleancut --selftest` verifies the bundled SHA-256 implementation.

### Build the `.deb` packages locally with Docker

No build dependencies needed on the host:

```sh
make docker-deb         # produces dist/cleancut_<version>_{amd64,arm64}.deb
```

Two pinned Ubuntu 24.04 containers build the packages natively (one per
architecture — the arm64 one runs through Docker's qemu emulation), run
lintian, install the package and execute the full test suite against it.
The arm64 build needs binfmt/qemu support, registered once with:

```sh
docker run --privileged --rm tonistiigi/binfmt --install arm64
```

## Usage

```
cleancut [OPTION]... [DIRECTORY]...
```

```
  -n, --dry-run           show what would be deleted, delete nothing
  -r, --recursive         recurse into subdirectories
  -k, --keep MODE         duplicate to keep: largest (default) | newest
      --trash             move files to the freedesktop.org trash
  -m, --min-size SIZE     ignore files smaller than SIZE (e.g. 64, 1M, 2G)
  -a, --min-age AGE       only delete partial/truncated files idle for AGE
                          (default 300s; accepts s/m/h/d suffixes)
      --hidden            include hidden files and directories
  -x, --one-file-system   do not cross filesystem boundaries when recursing
  -y, --yes               delete without asking (required when not on a TTY)
  -v, --verbose           explain what is skipped and why
  -q, --quiet             only print errors
  -h, --help              show help
  -V, --version           show version
```

### Examples

```sh
# Preview the cleanup of your downloads folder
cleancut --dry-run ~/Downloads

# Clean it without asking
cleancut --yes ~/Downloads

# Recursive clean of several folders, moving files to the trash
cleancut -r --trash ~/Downloads /mnt/data/incoming

# Keep the most recent copy of identical files, ignore files under 1 MB
cleancut --keep newest --min-size 1M ~/Downloads
```

Sample output:

```
duplicate: /home/u/Downloads/report (1).pdf (1.4 MB, keeping /home/u/Downloads/report.pdf)
truncated: /home/u/Downloads/movie (1).mp4 (700.0 MB, incomplete copy of /home/u/Downloads/movie.mp4)
partial:   /home/u/Downloads/setup.exe.crdownload (2.1 MB, interrupted download, 3h old)

3 file(s) to delete, 703.5 MB to free.
Delete these 3 file(s)? [y/N]
```

### Interactive safety

- On a terminal, cleancut prints the plan and asks for confirmation unless
  `--yes` is given.
- When **not** interactive (cron, scripts, CI) it refuses to delete unless
  you explicitly pass `--yes` or `--dry-run`.

### Exit status

| Code | Meaning |
|---|---|
| 0 | Success (including dry runs and an aborted confirmation) |
| 1 | Runtime error (unreadable directory, failed deletion, ...) |
| 2 | Usage error (bad option, or deletion attempted without `--yes` off-TTY) |

## Development

```
.
├── src/            # C sources (main, scan/analysis, sha256, trash, util)
├── tests/          # run_tests.sh — integration suite (make test)
├── docker/         # pinned Ubuntu 24.04 deb build environment
├── debian/         # debhelper packaging (native, compat 13)
├── cleancut.1      # man page
└── .github/        # CI + release workflows
```

- `make` — build.
- `make test` — integration tests (25 sandboxed checks).
- `make KCFLAGS=-Werror` — strict build (used by CI).
- `make deb` — build the `.deb` on a host with debhelper installed.
- `make docker-deb` — build both `.deb` packages in a container.

## Debian packaging

Native source format (`3.0 (native)`), debhelper compat 13, hardened build
flags via `dpkg-buildflags`, `Rules-Requires-Root: no`. Build with:

```sh
dpkg-buildpackage -us -uc -b
```

Each architecture is built natively (amd64 on an amd64 host, arm64 on an
arm64 host or in an emulated container via `make docker-deb`). The package
installs `/usr/bin/cleancut` and `/usr/share/man/man1/cleancut.1.gz`.

## Releasing

Releases are fully automated by
[`.github/workflows/release.yml`](.github/workflows/release.yml):

1. Bump the version in `VERSION` **and** add a matching entry to
   `debian/changelog` (e.g. `1.1.0`), then update `CHANGELOG.md`.
2. Commit and push a matching tag:

   ```sh
   git tag v1.1.0
   git push origin main --tags
   ```

3. The workflow verifies the tag against `debian/changelog`, builds and
   tests the project, builds the **amd64** and **arm64** `.deb` packages
   natively (the arm64 job runs on GitHub's ARM64 runner), creates a source
   tarball and checksums, and publishes everything on a GitHub release.

The tag gate is strict: if `vX.Y.Z` does not match the changelog version,
the workflow fails instead of publishing a mismatched package.

> **Note:** the `ubuntu-24.04-arm` runner is free for public repositories.
> On a private repository it requires a plan with ARM64 runner access;
> otherwise remove the arm64 entry from the matrix in
> `.github/workflows/release.yml`.

## Limitations

- Only regular files are analyzed; directories named like partial downloads
  (e.g. Safari `.download` bundles) are reported with `-v` but not removed.
- Truncation detection is strict-prefix based: a file is only removed when
  its content is *entirely* contained at the start of the larger file.
- `--trash` can only move files within the filesystem that holds your trash
  directory; others fall back to permanent deletion with a warning.

## License

MIT — see [LICENSE](LICENSE).
Copyright (c) 2026 Manuel Alejandro &lt;ale@manalejandro.com&gt;
