#ifndef SCAN_H
#define SCAN_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

#include "sha256.h"

/* Why a file was scheduled for deletion. */
enum reason {
    RS_PARTIAL = 1, /* stale interrupted download (*.part, *.crdownload, ...) */
    RS_DUPLICATE,   /* byte-identical to a kept file */
    RS_TRUNCATED    /* content is a strict byte prefix of a larger kept file */
};

typedef struct {
    char *path;
    long long size;
    time_t mtime;
    dev_t dev;
    ino_t ino;
    unsigned char hash[SHA256_LEN]; /* full content SHA-256 */
    unsigned char h4[SHA256_LEN];   /* SHA-256 of the first min(size, 4096) bytes */
    size_t keeper;                  /* index of the file kept instead of this one */
    bool hashed, hash_ok;
    bool h4_set;
    bool partial;    /* filename has a partial-download extension */
    bool copy_named; /* name carries a browser copy suffix: "(1)", "copy", ".1" */
    bool excluded;   /* hardlink twin, unreadable, ... : not analyzed */
    bool doomed;
    unsigned char reason;
} FileInfo;

typedef struct {
    FileInfo *v;
    size_t len, cap;
} FileList;

typedef struct {
    bool recursive, dry_run, yes, trash, hidden, xdev, verbose, quiet;
    bool keep_newest;
    long long min_size;
    long min_age; /* seconds */
} Options;

typedef struct {
    unsigned long long files, dirs;
    unsigned long long skipped_hidden, skipped_symlink, skipped_small;
    unsigned long long hardlink_dups, recent_partials, recent_cuts, read_errors;
} ScanStats;

void fl_push(FileList *fl, FileInfo fi);
void fl_free(FileList *fl);

/* Walk every root (file or directory) and fill `fl`. Returns non-zero if any
 * root could not be fully scanned. */
int collect_paths(char *const *roots, size_t nroots, const Options *opt,
                  FileList *fl, ScanStats *st);

/* Mark every file that should be deleted (sets doomed/reason/keeper). */
void analyze(FileList *fl, const Options *opt, ScanStats *st);

/* Indices of all doomed files sorted by path; caller frees. */
size_t *doomed_order(const FileList *fl, size_t *count);

/* Follow the keeper chain until a surviving file is reached. */
size_t resolve_keeper(const FileList *fl, size_t k);

#endif /* SCAN_H */
