#!/usr/bin/env bash
#
# cleancut integration test suite.
#
# Usage:
#   make test                             # build first, test ./cleancut
#   BIN=/path/to/cleancut tests/run_tests.sh
#
# Requires: bash, GNU coreutils (touch -d, dd). Every test runs in its own
# sandbox directory under a temporary tree that is always cleaned up.

set -Eeuo pipefail
export LC_ALL=C

ROOT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="${BIN:-${ROOT_DIR}/cleancut}"

if [[ ! -x "$BIN" ]]; then
    printf 'ERROR: %s not found or not executable; run "make" first\n' "$BIN" >&2
    exit 1
fi

WORKDIR="$(mktemp -d "${TMPDIR:-/tmp}/cleancut-tests.XXXXXXXX")"
cleanup() { rm -rf -- "$WORKDIR"; }
trap cleanup EXIT

PASS=0
FAIL=0

ok()  { PASS=$((PASS + 1)); printf '  ok    %s\n' "$1"; }
bad() { FAIL=$((FAIL + 1)); printf '  FAIL  %s\n' "$1"; }

# assert <description> <exit-status-of-condition>
assert() {
    if [[ "$2" -eq 0 ]]; then ok "$1"; else bad "$1"; fi
}

exists()  { [[ -e "$1" ]]; }
missing() { [[ ! -e "$1" ]]; }

# Run cleancut with --yes; output in OUT, exit status in RC.
OUT=""
RC=0
cc() {
    RC=0
    OUT="$("$BIN" --yes "$@" 2>&1)" || RC=$?
}

T=0
sandbox() {
    T=$((T + 1))
    SANDBOX="${WORKDIR}/t${T}"
    mkdir -p "$SANDBOX"
}

printf 'Running cleancut integration tests (%s)\n\n' "$BIN"

# ---------------------------------------------------------------- selftest
if "$BIN" --selftest >/dev/null 2>&1; then r=0; else r=1; fi
assert "sha256 selftest passes" "$r"

# ----------------------------------------------------------------- version
if "$BIN" --version 2>/dev/null | grep -q '^cleancut '; then r=0; else r=1; fi
assert "--version prints the tool name" "$r"

# ------------------------------------------- exact duplicates, keep original
sandbox
printf 'the same content\n' > "$SANDBOX/report.pdf"
cp -p "$SANDBOX/report.pdf" "$SANDBOX/report (1).pdf"
cp -p "$SANDBOX/report.pdf" "$SANDBOX/report (2).pdf"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/report.pdf" \
   && missing "$SANDBOX/report (1).pdf" && missing "$SANDBOX/report (2).pdf"; then
    r=0
else
    r=1
fi
assert "identical copies are removed, original kept" "$r"

# --------------------------------------------------- --keep newest strategy
sandbox
printf 'the same content\n' > "$SANDBOX/report.pdf"
cp "$SANDBOX/report.pdf" "$SANDBOX/report (1).pdf"
cp "$SANDBOX/report.pdf" "$SANDBOX/report (2).pdf"
touch -d '3 hours ago' "$SANDBOX/report.pdf"
touch -d '2 hours ago' "$SANDBOX/report (1).pdf"
# report (2).pdf keeps the current time -> newest
cc "$SANDBOX" --keep newest
if [[ $RC -eq 0 ]] && missing "$SANDBOX/report.pdf" \
   && missing "$SANDBOX/report (1).pdf" && exists "$SANDBOX/report (2).pdf"; then
    r=0
else
    r=1
fi
assert "--keep newest keeps the most recent copy" "$r"

# ------------------------------- truncated copy with an unrelated NAME ---
# Content-based detection: any file can be a truncated duplicate.
sandbox
head -c 16384 /dev/urandom > "$SANDBOX/big-archive.bin"
head -c 8192 "$SANDBOX/big-archive.bin" > "$SANDBOX/notes.dat"
cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && exists "$SANDBOX/big-archive.bin" \
   && missing "$SANDBOX/notes.dat"; then
    r=0
else
    r=1
fi
assert "prefix file with unrelated name removed as truncated" "$r"

# ---------------------------------------- truncated browser-style copy ----
sandbox
head -c 16384 /dev/urandom > "$SANDBOX/movie.mp4"
head -c 4096 "$SANDBOX/movie.mp4" > "$SANDBOX/movie (1).mp4"
cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && exists "$SANDBOX/movie.mp4" \
   && missing "$SANDBOX/movie (1).mp4"; then
    r=0
else
    r=1
fi
assert "cut-off re-download copy is removed" "$r"

# ------------------------------ small files (<4K) detected as prefixes ----
sandbox
head -c 3000 /dev/urandom > "$SANDBOX/full.dat"
head -c 120 "$SANDBOX/full.dat" > "$SANDBOX/head.dat"
head -c 300 /dev/urandom > "$SANDBOX/tiny.dat"  # unrelated small file
cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && exists "$SANDBOX/full.dat" && missing "$SANDBOX/head.dat" \
   && exists "$SANDBOX/tiny.dat"; then
    r=0
else
    r=1
fi
assert "small prefix file detected, unrelated small file kept" "$r"

# ------------------------ deep truncation chain: A ⊂ B ⊂ C keeps only C ---
sandbox
head -c 12000 /dev/urandom > "$SANDBOX/c.bin"
head -c 9000 "$SANDBOX/c.bin" > "$SANDBOX/b.bin"
head -c 5000 "$SANDBOX/c.bin" > "$SANDBOX/a.bin"
cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && missing "$SANDBOX/a.bin" && missing "$SANDBOX/b.bin" \
   && exists "$SANDBOX/c.bin"; then
    r=0
else
    r=1
fi
assert "truncation chain collapses onto the largest file" "$r"

# ----------------------------- same family, different content -> untouched
sandbox
head -c 8192 /dev/urandom > "$SANDBOX/doc.pdf"
head -c 4096 /dev/urandom > "$SANDBOX/doc (1).pdf"
cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && exists "$SANDBOX/doc.pdf" && exists "$SANDBOX/doc (1).pdf"; then
    r=0
else
    r=1
fi
assert "different-content family members are kept" "$r"

# ------------------------- same size, different content -> not duplicates
sandbox
head -c 8192 /dev/urandom > "$SANDBOX/a.bin"
head -c 8192 /dev/urandom > "$SANDBOX/b.bin"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/a.bin" && exists "$SANDBOX/b.bin"; then
    r=0
else
    r=1
fi
assert "same-size random files are not duplicates" "$r"

# --------------- same size, differing only in the last byte -> not duplicates
sandbox
head -c 8192 /dev/urandom > "$SANDBOX/p.bin"
cp "$SANDBOX/p.bin" "$SANDBOX/q.bin"
printf 'X' | dd of="$SANDBOX/q.bin" bs=1 seek=8191 conv=notrunc status=none
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/p.bin" && exists "$SANDBOX/q.bin"; then
    r=0
else
    r=1
fi
assert "files differing in one byte are not duplicates" "$r"

# ------------------------------------------------ stale partial downloads
sandbox
printf 'partial data\n' > "$SANDBOX/game.zip.crdownload"
touch -d '2 hours ago' "$SANDBOX/game.zip.crdownload"
printf 'partial data\n' > "$SANDBOX/now.zip.part"  # fresh: still downloading
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && missing "$SANDBOX/game.zip.crdownload" \
   && exists "$SANDBOX/now.zip.part"; then
    r=0
else
    r=1
fi
assert "stale .crdownload removed, fresh .part protected" "$r"

cc "$SANDBOX" --min-age 0
if [[ $RC -eq 0 ]] && missing "$SANDBOX/now.zip.part"; then r=0; else r=1; fi
assert "--min-age 0 removes the fresh .part too" "$r"

# ---------------------------------------------------------------- dry-run
sandbox
printf 'dup\n' > "$SANDBOX/f.txt"
cp -p "$SANDBOX/f.txt" "$SANDBOX/f (1).txt"
RC=0
OUT="$("$BIN" --dry-run "$SANDBOX" 2>&1)" || RC=$?
if [[ $RC -eq 0 ]] && exists "$SANDBOX/f.txt" && exists "$SANDBOX/f (1).txt" \
   && printf '%s' "$OUT" | grep -q 'duplicate:' \
   && printf '%s' "$OUT" | grep -q 'dry-run'; then
    r=0
else
    r=1
fi
assert "--dry-run reports but deletes nothing" "$r"

# --------------------------------------- non-interactive requires --yes
sandbox
printf 'dup\n' > "$SANDBOX/f.txt"
cp -p "$SANDBOX/f.txt" "$SANDBOX/f (1).txt"
RC=0
OUT="$("$BIN" "$SANDBOX" </dev/null 2>&1)" || RC=$?
if [[ $RC -eq 2 ]] && exists "$SANDBOX/f (1).txt"; then r=0; else r=1; fi
assert "refuses to delete without --yes when not interactive" "$r"

# ------------------------------------------------------------- recursion
sandbox
mkdir -p "$SANDBOX/level1/level2"
printf 'r\n' > "$SANDBOX/root.txt"
cp -p "$SANDBOX/root.txt" "$SANDBOX/root (1).txt"
printf 'd\n' > "$SANDBOX/level1/deep.txt"
cp -p "$SANDBOX/level1/deep.txt" "$SANDBOX/level1/level2/deep (1).txt"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && missing "$SANDBOX/root (1).txt" \
   && exists "$SANDBOX/level1/deep.txt" \
   && exists "$SANDBOX/level1/level2/deep (1).txt"; then
    r=0
else
    r=1
fi
assert "without -r only the top level is cleaned" "$r"
cc "$SANDBOX" -r
if [[ $RC -eq 0 ]] && exists "$SANDBOX/level1/deep.txt" \
   && missing "$SANDBOX/level1/level2/deep (1).txt"; then
    r=0
else
    r=1
fi
assert "with -r nested duplicates are cleaned" "$r"

# ------------------------------------------------------------------ trash
sandbox
FAKEHOME="${WORKDIR}/home-t${T}"
mkdir -p "$FAKEHOME"
printf 'dup\n' > "$SANDBOX/f.txt"
cp -p "$SANDBOX/f.txt" "$SANDBOX/f (1).txt"
RC=0
OUT="$(HOME="$FAKEHOME" "$BIN" --yes --trash "$SANDBOX" 2>&1)" || RC=$?
TRASHED="${FAKEHOME}/.local/share/Trash/files/f (1).txt"
INFO="${FAKEHOME}/.local/share/Trash/info/f (1).txt.trashinfo"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/f.txt" && missing "$SANDBOX/f (1).txt" \
   && exists "$TRASHED" && exists "$INFO" && grep -q '^Path=' "$INFO"; then
    r=0
else
    r=1
fi
assert "--trash moves files to the freedesktop trash" "$r"

# -------------------------------------------------------- hardlink twins
sandbox
printf 'linked\n' > "$SANDBOX/h.txt"
ln "$SANDBOX/h.txt" "$SANDBOX/h (1).txt"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/h.txt" && exists "$SANDBOX/h (1).txt"; then
    r=0
else
    r=1
fi
assert "hardlink twins are left alone" "$r"

# ----------------------------------------------------------- empty files
sandbox
: > "$SANDBOX/empty1.txt"
: > "$SANDBOX/empty2.txt"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/empty1.txt" && exists "$SANDBOX/empty2.txt"; then
    r=0
else
    r=1
fi
assert "empty files are never touched" "$r"

# ------------------------------------------------------------ hidden files
sandbox
printf 'h\n' > "$SANDBOX/.hidden.txt"
cp -p "$SANDBOX/.hidden.txt" "$SANDBOX/.hidden (1).txt"
cc "$SANDBOX"
if [[ $RC -eq 0 ]] && exists "$SANDBOX/.hidden (1).txt"; then r=0; else r=1; fi
assert "hidden files skipped by default" "$r"
cc "$SANDBOX" --hidden
if [[ $RC -eq 0 ]] && exists "$SANDBOX/.hidden.txt" \
   && missing "$SANDBOX/.hidden (1).txt"; then
    r=0
else
    r=1
fi
assert "--hidden includes hidden duplicates" "$r"

# ------------------------------------------------------------- --min-size
sandbox
printf 'small\n' > "$SANDBOX/s.txt"
cp -p "$SANDBOX/s.txt" "$SANDBOX/s (1).txt"
head -c 2048 /dev/zero > "$SANDBOX/l.bin"
cp -p "$SANDBOX/l.bin" "$SANDBOX/l (1).bin"
cc "$SANDBOX" --min-size 1K
if [[ $RC -eq 0 ]] && exists "$SANDBOX/s (1).txt" && missing "$SANDBOX/l (1).bin"; then
    r=0
else
    r=1
fi
assert "--min-size filters small files out" "$r"

# ------------------------------------------------------------ usage errors
RC=0
OUT="$("$BIN" --keep bogus . 2>&1)" || RC=$?
if [[ $RC -eq 2 ]]; then r=0; else r=1; fi
assert "invalid --keep exits with usage error (2)" "$r"

RC=0
OUT="$("$BIN" --dry-run "$WORKDIR/does-not-exist" 2>&1)" || RC=$?
if [[ $RC -eq 1 ]]; then r=0; else r=1; fi
assert "missing directory exits with runtime error (1)" "$r"

printf '\npassed: %d, failed: %d\n' "$PASS" "$FAIL"
if [[ $FAIL -ne 0 ]]; then
    exit 1
fi
