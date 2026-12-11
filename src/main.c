#include "scan.h"
#include "sha256.h"
#include "trash.h"
#include "util.h"

#include <err.h>
#include <errno.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef VERSION
#define VERSION "0.0.0-dev"
#endif

#define COL_OFF  "\x1b[0m"
#define COL_BOLD "\x1b[1m"
#define COL_YEL  "\x1b[1;33m"
#define COL_MAG  "\x1b[1;35m"
#define COL_RED  "\x1b[1;31m"
#define COL_GRN  "\x1b[1;32m"

static bool use_color;

static const char *col(const char *code)
{
    return use_color ? code : "";
}

static void usage(FILE *out)
{
    fputs(
"cleancut " VERSION " - clean duplicate, truncated and partial files from downloads\n"
"\n"
"Usage: cleancut [OPTION]... [DIRECTORY]...\n"
"\n"
"Scans DIRECTORY... (default: current directory) and removes:\n"
"  duplicates   byte-identical files (SHA-256), including browser copies\n"
"               such as \"file (1).pdf\"\n"
"  truncated    any file whose content is a strict byte prefix of a larger\n"
"               file, whatever its name or extension (cut-off downloads)\n"
"  partial      stale interrupted downloads: *.crdownload, *.part, *.aria2 ...\n"
"\n"
"Options:\n"
"  -n, --dry-run           show what would be deleted, delete nothing\n"
"  -r, --recursive         recurse into subdirectories\n"
"  -k, --keep MODE         duplicate to keep: largest (default) | newest\n"
"      --trash             move files to the freedesktop.org trash instead\n"
"                          of deleting them\n"
"  -m, --min-size SIZE     ignore files smaller than SIZE (e.g. 64, 1M, 2G)\n"
"  -a, --min-age AGE       only delete partial/truncated files idle for AGE\n"
"                          (default 300s; accepts s/m/h/d suffixes), so\n"
"                          downloads still in progress are protected\n"
"      --hidden            include hidden files and directories\n"
"  -x, --one-file-system   do not cross filesystem boundaries when recursing\n"
"  -y, --yes               delete without asking (required when not on a TTY)\n"
"  -v, --verbose           explain what is skipped and why\n"
"  -q, --quiet             only print errors\n"
"  -h, --help              show this help\n"
"  -V, --version           show version\n"
"\n"
"The larger file of a truncated pair is always kept (no data is lost);\n"
"--keep applies to byte-identical duplicates. Empty files are never touched.\n"
"Without --dry-run or --yes, cleancut asks for confirmation on a terminal\n"
"and refuses to delete when it is not interactive.\n"
"\n"
"Exit status: 0 success, 1 runtime error, 2 usage error.\n"
"\n"
"Examples:\n"
"  cleancut --dry-run ~/Downloads      preview the cleanup\n"
"  cleancut --yes ~/Downloads          clean without asking\n"
"  cleancut -r --trash ~/Downloads     recursive, move to trash\n",
        out);
}

static void print_plan(const FileList *fl, const size_t *order, size_t nd)
{
    char sz[32], ab[16];

    for (size_t i = 0; i < nd; i++) {
        const FileInfo *f = &fl->v[order[i]];
        human_size(f->size, sz, sizeof sz);
        switch (f->reason) {
        case RS_DUPLICATE: {
            size_t k = resolve_keeper(fl, f->keeper);
            printf("%sduplicate:%s %s (%s, keeping %s)\n",
                   col(COL_YEL), col(COL_OFF), f->path, sz,
                   k == SIZE_MAX ? "?" : fl->v[k].path);
            break;
        }
        case RS_TRUNCATED: {
            size_t k = resolve_keeper(fl, f->keeper);
            printf("%struncated:%s %s (%s, incomplete copy of %s)\n",
                   col(COL_MAG), col(COL_OFF), f->path, sz,
                   k == SIZE_MAX ? "?" : fl->v[k].path);
            break;
        }
        case RS_PARTIAL:
            human_age(difftime(time(NULL), f->mtime), ab, sizeof ab);
            printf("%spartial:%s   %s (%s, interrupted download, %s old)\n",
                   col(COL_RED), col(COL_OFF), f->path, sz, ab);
            break;
        }
    }
}

enum {
    OPT_TRASH = 256,
    OPT_HIDDEN,
    OPT_SELFTEST
};

int main(int argc, char **argv)
{
    Options opt = { 0 };
    opt.min_age = 300;

    static const struct option longs[] = {
        { "dry-run", no_argument, NULL, 'n' },
        { "recursive", no_argument, NULL, 'r' },
        { "keep", required_argument, NULL, 'k' },
        { "min-size", required_argument, NULL, 'm' },
        { "min-age", required_argument, NULL, 'a' },
        { "trash", no_argument, NULL, OPT_TRASH },
        { "hidden", no_argument, NULL, OPT_HIDDEN },
        { "one-file-system", no_argument, NULL, 'x' },
        { "verbose", no_argument, NULL, 'v' },
        { "quiet", no_argument, NULL, 'q' },
        { "yes", no_argument, NULL, 'y' },
        { "force", no_argument, NULL, 'y' },
        { "help", no_argument, NULL, 'h' },
        { "version", no_argument, NULL, 'V' },
        { "selftest", no_argument, NULL, OPT_SELFTEST },
        { NULL, 0, NULL, 0 }
    };

    int c;
    while ((c = getopt_long(argc, argv, "nrk:m:a:xvqyhV", longs, NULL)) != -1) {
        switch (c) {
        case 'n': opt.dry_run = true; break;
        case 'r': opt.recursive = true; break;
        case 'k':
            if (!strcmp(optarg, "largest") || !strcmp(optarg, "biggest"))
                opt.keep_newest = false;
            else if (!strcmp(optarg, "newest") || !strcmp(optarg, "latest") ||
                     !strcmp(optarg, "last"))
                opt.keep_newest = true;
            else
                errx(2, "invalid --keep mode '%s' (expected 'largest' or 'newest')",
                     optarg);
            break;
        case 'm':
            if (!parse_size(optarg, &opt.min_size))
                errx(2, "invalid --min-size: '%s' (try 64, 1M, 2G)", optarg);
            break;
        case 'a':
            if (!parse_age(optarg, &opt.min_age))
                errx(2, "invalid --min-age: '%s' (try 300, 5m, 2h, 1d)", optarg);
            break;
        case OPT_TRASH: opt.trash = true; break;
        case OPT_HIDDEN: opt.hidden = true; break;
        case 'x': opt.xdev = true; break;
        case 'v': opt.verbose = true; break;
        case 'q': opt.quiet = true; break;
        case 'y': opt.yes = true; break;
        case 'h': usage(stdout); return 0;
        case 'V': printf("cleancut %s\n", VERSION); return 0;
        case OPT_SELFTEST:
            return sha256_selftest() == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
        default:
            usage(stderr);
            return 2;
        }
    }

    use_color = isatty(STDOUT_FILENO) && !getenv("NO_COLOR");

    char *def_root = ".";
    char **roots = (optind < argc) ? argv + optind : &def_root;
    size_t nroots = (optind < argc) ? (size_t)(argc - optind) : 1;

    FileList fl = { 0 };
    ScanStats st = { 0 };
    int rc = collect_paths(roots, nroots, &opt, &fl, &st);

    analyze(&fl, &opt, &st);

    if (opt.verbose)
        warnx("scanned %llu file(s) in %llu dir(s); skipped: %llu hidden, "
              "%llu symlink(s), %llu below min-size, %llu hardlink twin(s), "
              "%llu active partial(s), %llu fresh truncated, %llu unreadable",
              st.files, st.dirs, st.skipped_hidden, st.skipped_symlink,
              st.skipped_small, st.hardlink_dups, st.recent_partials,
              st.recent_cuts, st.read_errors);

    size_t nd = 0;
    size_t *order = doomed_order(&fl, &nd);
    long long bytes = 0;
    for (size_t i = 0; i < nd; i++)
        bytes += fl.v[order[i]].size;

    if (nd == 0) {
        if (!opt.quiet)
            printf("Nothing to clean: no duplicate, truncated or partial "
                   "files found.\n");
        free(order);
        fl_free(&fl);
        return rc;
    }

    char szbuf[32];
    if (!opt.quiet) {
        print_plan(&fl, order, nd);
        printf("\n%s%zu file(s) to delete, %s to free.%s\n", col(COL_BOLD),
               nd, human_size(bytes, szbuf, sizeof szbuf), col(COL_OFF));
    }

    if (opt.dry_run) {
        if (!opt.quiet)
            printf("dry-run: nothing was deleted.\n");
        free(order);
        fl_free(&fl);
        return rc;
    }

    if (!opt.yes) {
        if (isatty(STDIN_FILENO) && isatty(STDOUT_FILENO)) {
            fprintf(stderr, "Delete these %zu file(s)? [y/N] ", nd);
            fflush(stderr);
            char line[64];
            if (!fgets(line, sizeof line, stdin) ||
                (line[0] != 'y' && line[0] != 'Y')) {
                fprintf(stderr, "Aborted, nothing was deleted.\n");
                free(order);
                fl_free(&fl);
                return 0;
            }
        } else {
            fflush(stdout);
            errx(2, "refusing to delete without confirmation; use --yes to "
                    "delete or --dry-run to preview");
        }
    }

    Trash trash = { 0 };
    bool trash_ok = false;
    if (opt.trash) {
        trash_ok = trash_init(&trash);
        if (!trash_ok)
            warnx("--trash requested but no trash directory is available; "
                  "files will be deleted permanently");
    }

    size_t deleted = 0;
    long long freed_bytes = 0;
    unsigned int errors = 0;
    for (size_t i = 0; i < nd; i++) {
        FileInfo *f = &fl.v[order[i]];
        struct stat s;
        if (lstat(f->path, &s) != 0) {
            warnx("%s: %s", f->path, strerror(errno));
            errors++;
            continue;
        }
        bool removed = false;
        if (opt.trash && trash_ok) {
            char *err = NULL;
            int r = trash_move(&trash, f->path, &s, &err);
            if (r == TRASH_OK) {
                removed = true;
            } else if (r == TRASH_XDEV) {
                warnx("%s: not on the trash filesystem, deleting permanently",
                      f->path);
            } else {
                warnx("%s", err ? err : "cannot move to trash");
                free(err);
                errors++;
                continue;
            }
        }
        if (!removed && unlink(f->path) != 0) {
            warnx("cannot delete %s: %s", f->path, strerror(errno));
            errors++;
            continue;
        }
        deleted++;
        freed_bytes += f->size;
    }

    if (!opt.quiet)
        printf("%s%zu file(s) %s, %s freed.%s\n", col(COL_GRN), deleted,
               (opt.trash && trash_ok) ? "moved to trash" : "deleted",
               human_size(freed_bytes, szbuf, sizeof szbuf), col(COL_OFF));

    free(order);
    fl_free(&fl);
    free(trash.dir);
    return errors ? 1 : rc;
}
