# Changelog

All notable changes to this project will be documented in this file.

The format is based on [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and this project adheres to [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [1.0.0] - 2026-12-11

### Added

- `cleancut`, a command-line tool that cleans duplicate, truncated and
  partial files from download folders.
- Content-based duplicate detection using SHA-256 digests, including
  browser-style copies such as `file (1).pdf`.
- Content-based detection of truncated files: any file whose content is a
  strict byte prefix of a larger file is treated as a cut-off copy,
  regardless of its name or extension.
- Removal of stale interrupted downloads (`.crdownload`, `.part`, `.aria2`,
  `.!qB` and friends), protected by an idle-time guard (`--min-age`) so
  active downloads are never touched.
- Keep strategies for duplicates: `--keep largest` (default) and
  `--keep newest`.
- Safety features: `--dry-run`, interactive confirmation prompt, refusal to
  delete without `--yes` when not attached to a terminal, and freedesktop.org
  trash support via `--trash`.
- Recursive scanning (`--recursive`), hidden-file opt-in (`--hidden`),
  one-file-system mode (`--one-file-system`), size filter (`--min-size`)
  and quiet/verbose output modes.
- Debian packaging (`debian/`) producing `cleancut_<version>_<arch>.deb`.
- GitHub Actions: CI (build, tests, package, lintian) and a release workflow
  that builds amd64 and arm64 `.deb` packages plus a source tarball and
  publishes them on every `v*.*.*` tag.
- Integration test suite (`tests/run_tests.sh`) and SHA-256 self-test
  (`cleancut --selftest`).

[1.0.0]: https://github.com/manalejandro/cleancut/releases/tag/v1.0.0
