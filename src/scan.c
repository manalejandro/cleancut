#include "scan.h"
#include "util.h"

#include <ctype.h>
#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#define HEADER_SIZE 4096

/* Extensions left behind by interrupted downloads. Any regular file whose
 * name ends with one of these is treated as a partial download. */
static const char *const PARTIAL_EXTS[] = {
    ".crdownload", /* Chrome, Edge, Brave, Opera */
    ".part",       /* Firefox, generic */
    ".part.meta",  /* Firefox metadata */
    ".partial",    /* legacy Edge */
    ".aria2",      /* aria2 control file */
    ".!qb",        /* qBittorrent */
    ".!ut",        /* uTorrent */
    ".!bt",        /* BitComet */
    ".opdownload", /* legacy Opera */
    ".deskpart",   /* GetRight */
    ".pdown",      /* Internet Explorer */
    ".fcdt",       /* Free Download Manager */
    ".download",   /* Safari */
    NULL
};

static const FileList *g_fl; /* used by the qsort comparators below */

/* ------------------------------------------------------------------ */
/* File list                                                           */
/* ------------------------------------------------------------------ */

void fl_push(FileList *fl, FileInfo fi)
{
    if (fl->len == fl->cap) {
        fl->cap = fl->cap ? fl->cap * 2 : 256;
        fl->v = xrealloc(fl->v, fl->cap * sizeof *fl->v);
    }
    fl->v[fl->len++] = fi;
}

void fl_free(FileList *fl)
{
    for (size_t i = 0; i < fl->len; i++)
        free(fl->v[i].path);
    free(fl->v);
    fl->v = NULL;
    fl->len = fl->cap = 0;
}

/* ------------------------------------------------------------------ */
/* Name classification                                                 */
/* ------------------------------------------------------------------ */

static bool has_partial_ext(const char *name)
{
    for (size_t i = 0; PARTIAL_EXTS[i]; i++)
        if (ci_ends_with(name, PARTIAL_EXTS[i]))
            return true;
    return false;
}

static bool str_is_digits(const char *s)
{
    if (!*s)
        return false;
    for (; *s; s++)
        if (!isdigit((unsigned char)*s))
            return false;
    return true;
}

/* Strip a trailing "(2)", " (2)", "[2]" or " [2]" marker; the base name
 * must survive, otherwise nothing is stripped. */
static bool strip_paren_copy(char *b)
{
    size_t n = strlen(b);
    char open;

    if (n < 3)
        return false;
    if (b[n - 1] == ')')
        open = '(';
    else if (b[n - 1] == ']')
        open = '[';
    else
        return false;

    size_t j = n - 2;
    if (!isdigit((unsigned char)b[j]))
        return false;
    while (j > 0 && isdigit((unsigned char)b[j - 1]))
        j--;
    if (j == 0 || b[j - 1] != open)
        return false;

    size_t cut = j - 1;
    if (cut > 0 && b[cut - 1] == ' ')
        cut--;
    if (cut == 0)
        return false;
    b[cut] = '\0';
    return true;
}

/* Strip a trailing " copy", "-copy" or "_copy" (case-insensitive). */
static bool strip_word_copy(char *b)
{
    size_t n = strlen(b);

    if (n < 5 || strcasecmp(b + n - 4, "copy") != 0)
        return false;
    char sep = b[n - 5];
    if (sep != ' ' && sep != '-' && sep != '_')
        return false;

    char saved = b[n - 5];
    b[n - 5] = '\0';
    size_t m = n - 5;
    while (m > 0 && (b[m - 1] == ' ' || b[m - 1] == '-' || b[m - 1] == '_'))
        m--;
    if (m == 0) {
        b[n - 5] = saved;
        return false;
    }
    b[m] = '\0';
    return true;
}

static bool ends_with_copy_marker(const char *name, size_t n)
{
    char *t = xstrndup(name, n);
    bool r = strip_paren_copy(t) || strip_word_copy(t);
    free(t);
    return r;
}

/* True if the name carries a browser/downloader copy suffix such as
 * "file (1).pdf", "file[1].pdf", "file copy.pdf" or wget's "file.pdf.1".
 * Only used to prefer original names when breaking keep ties. */
static bool name_is_copy(const char *name)
{
    const char *dot = strrchr(name, '.');

    /* wget-style trailing ".N" */
    if (dot && dot != name && str_is_digits(dot + 1))
        return true;

    if (ends_with_copy_marker(name, strlen(name)))
        return true;
    /* The marker may sit before any extension segment: "f (1).tar.gz". */
    for (const char *p = name; (p = strchr(p, '.')) != NULL; p++) {
        if (p == name)
            continue;
        if (ends_with_copy_marker(name, (size_t)(p - name)))
            return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* Directory walking                                                   */
/* ------------------------------------------------------------------ */

static void add_file(const char *path, const char *name, const struct stat *s,
                     const Options *opt, FileList *fl, ScanStats *st)
{
    if ((long long)s->st_size < opt->min_size) {
        st->skipped_small++;
        return;
    }
    FileInfo fi = { 0 };
    fi.path = xstrdup(path);
    fi.size = (long long)s->st_size;
    fi.mtime = s->st_mtime;
    fi.dev = s->st_dev;
    fi.ino = s->st_ino;
    fi.keeper = SIZE_MAX;
    fi.partial = has_partial_ext(name);
    fi.copy_named = name_is_copy(name);
    fl_push(fl, fi);
    st->files++;
}

static int walk_dir(const char *path, dev_t rootdev, const Options *opt,
                    FileList *fl, ScanStats *st)
{
    DIR *d = opendir(path);
    if (!d) {
        warnx("cannot open %s: %s", path, strerror(errno));
        return 1;
    }
    st->dirs++;

    int rc = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        const char *name = de->d_name;
        if (!strcmp(name, ".") || !strcmp(name, ".."))
            continue;
        if (name[0] == '.' && !opt->hidden) {
            st->skipped_hidden++;
            continue;
        }
        char *full = xasprintf("%s/%s", path, name);
        struct stat s;
        if (lstat(full, &s) != 0) {
            warnx("cannot stat %s: %s", full, strerror(errno));
            rc = 1;
            free(full);
            continue;
        }
        if (S_ISLNK(s.st_mode)) {
            /* Never follow symlinks; deleting the link itself would not
             * free space and resolving it could escape the scan root. */
            st->skipped_symlink++;
            free(full);
            continue;
        }
        if (S_ISDIR(s.st_mode)) {
            if (has_partial_ext(name)) {
                if (opt->verbose)
                    warnx("skipping partial-download directory: %s", full);
            } else if (!opt->recursive) {
                /* subdirectories are only visited with --recursive */
            } else if (opt->xdev && s.st_dev != rootdev) {
                if (opt->verbose)
                    warnx("skipping directory on another filesystem: %s", full);
            } else if (walk_dir(full, rootdev, opt, fl, st) != 0) {
                rc = 1;
            }
            free(full);
            continue;
        }
        if (!S_ISREG(s.st_mode)) {
            free(full);
            continue;
        }
        add_file(full, name, &s, opt, fl, st);
        free(full);
    }
    closedir(d);
    return rc;
}

static char *normalize_root(const char *r)
{
    size_t n = strlen(r);
    while (n > 1 && r[n - 1] == '/')
        n--;
    return xstrndup(r, n);
}

static int cmp_by_dev_ino(const void *pa, const void *pb)
{
    const FileInfo *a = &g_fl->v[*(const size_t *)pa];
    const FileInfo *b = &g_fl->v[*(const size_t *)pb];

    if (a->dev != b->dev)
        return a->dev < b->dev ? -1 : 1;
    if (a->ino != b->ino)
        return a->ino < b->ino ? -1 : 1;
    return strcmp(a->path, b->path);
}

/* Two names for the same inode are hardlinks (or the same root listed
 * twice): deleting one frees nothing and could surprise the user, so all
 * but the first are excluded from the analysis. */
static void mark_hardlink_twins(FileList *fl, ScanStats *st)
{
    if (fl->len < 2)
        return;

    size_t *idx = xmalloc(fl->len * sizeof *idx);
    for (size_t i = 0; i < fl->len; i++)
        idx[i] = i;
    g_fl = fl;
    qsort(idx, fl->len, sizeof *idx, cmp_by_dev_ino);
    for (size_t i = 1; i < fl->len; i++) {
        const FileInfo *a = &fl->v[idx[i - 1]];
        const FileInfo *b = &fl->v[idx[i]];
        if (a->dev == b->dev && a->ino == b->ino) {
            fl->v[idx[i]].excluded = true;
            st->hardlink_dups++;
        }
    }
    free(idx);
}

int collect_paths(char *const *roots, size_t nroots, const Options *opt,
                  FileList *fl, ScanStats *st)
{
    int rc = 0;

    for (size_t i = 0; i < nroots; i++) {
        char *root = normalize_root(roots[i]);
        struct stat s;
        if (lstat(root, &s) != 0) {
            warnx("cannot access %s: %s", roots[i], strerror(errno));
            rc = 1;
            free(root);
            continue;
        }
        if (S_ISREG(s.st_mode)) {
            const char *slash = strrchr(root, '/');
            add_file(root, slash ? slash + 1 : root, &s, opt, fl, st);
        } else if (S_ISDIR(s.st_mode)) {
            if (walk_dir(root, s.st_dev, opt, fl, st) != 0)
                rc = 1;
        } else {
            warnx("skipping %s: not a regular file or directory", roots[i]);
        }
        free(root);
    }
    mark_hardlink_twins(fl, st);
    return rc;
}

/* ------------------------------------------------------------------ */
/* Analysis                                                            */
/* ------------------------------------------------------------------ */

static bool eligible(const FileInfo *f)
{
    return !f->partial && !f->excluded && !f->doomed && f->size > 0;
}

static ssize_t read_up_to(int fd, void *buf, size_t n)
{
    size_t off = 0;

    while (off < n) {
        ssize_t r = read(fd, (char *)buf + off, n - off);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (r == 0)
            break;
        off += (size_t)r;
    }
    return (ssize_t)off;
}

static bool read_header(const char *path, unsigned char *buf, size_t want,
                        size_t *got)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    ssize_t r = read_up_to(fd, buf, want);
    close(fd);
    if (r < 0)
        return false;
    *got = (size_t)r;
    return true;
}

/* True when `a` deserves to be kept over `b`. */
static bool better_keeper(const FileInfo *a, const FileInfo *b, bool keep_newest)
{
    if (keep_newest) {
        if (a->mtime != b->mtime)
            return a->mtime > b->mtime;
    } else {
        if (a->size != b->size)
            return a->size > b->size;
    }
    if (a->copy_named != b->copy_named)
        return !a->copy_named; /* prefer the original name */
    if (!keep_newest && a->mtime != b->mtime)
        return a->mtime < b->mtime; /* oldest is usually the original */
    return strcmp(a->path, b->path) < 0;
}

static bool hash_file_full(const char *path, unsigned char out[SHA256_LEN])
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;

    sha256_ctx c;
    sha256_init(&c);
    unsigned char buf[65536];
    bool ok = true;
    for (;;) {
        ssize_t r = read_up_to(fd, buf, sizeof buf);
        if (r < 0) {
            ok = false;
            break;
        }
        if (r == 0)
            break;
        sha256_update(&c, buf, (size_t)r);
    }
    close(fd);
    if (ok)
        sha256_final(&c, out);
    return ok;
}

/* True when the first `small_size` bytes of `big` are exactly the content
 * of `small` (i.e. `small` is a byte prefix of `big`). Aborts at the first
 * mismatching chunk. */
static bool is_prefix_file(const char *small, const char *big,
                           long long small_size)
{
    int fs = open(small, O_RDONLY);
    if (fs < 0)
        return false;
    int fb = open(big, O_RDONLY);
    if (fb < 0) {
        close(fs);
        return false;
    }

    bool ok = true;
    long long rem = small_size;
    unsigned char b1[16384], b2[16384];
    while (rem > 0) {
        size_t want = rem > (long long)sizeof b1 ? sizeof b1 : (size_t)rem;
        ssize_t n1 = read_up_to(fs, b1, want);
        ssize_t n2 = read_up_to(fb, b2, want);
        if (n1 != (ssize_t)want || n2 != (ssize_t)want ||
            memcmp(b1, b2, want) != 0) {
            ok = false;
            break;
        }
        rem -= (long long)want;
    }
    close(fs);
    close(fb);
    return ok;
}

static void mark_stale_partials(FileList *fl, const Options *opt, ScanStats *st)
{
    time_t now = time(NULL);

    for (size_t i = 0; i < fl->len; i++) {
        FileInfo *f = &fl->v[i];
        if (!f->partial || f->excluded)
            continue;
        double age = difftime(now, f->mtime);
        if (age >= (double)opt->min_age) {
            f->doomed = true;
            f->reason = RS_PARTIAL;
        } else {
            st->recent_partials++;
            if (opt->verbose) {
                char ab[16];
                warnx("skipping recent partial file (%s old < %lds), it may "
                      "still be downloading: %s",
                      human_age(age, ab, sizeof ab), opt->min_age, f->path);
            }
        }
    }
}

static int cmp_by_size(const void *pa, const void *pb)
{
    const FileInfo *a = &g_fl->v[*(const size_t *)pa];
    const FileInfo *b = &g_fl->v[*(const size_t *)pb];

    if (a->size != b->size)
        return a->size < b->size ? -1 : 1;
    return strcmp(a->path, b->path);
}

static int cmp_by_size_desc(const void *pa, const void *pb)
{
    const FileInfo *a = &g_fl->v[*(const size_t *)pa];
    const FileInfo *b = &g_fl->v[*(const size_t *)pb];

    if (a->size != b->size)
        return a->size > b->size ? -1 : 1;
    return strcmp(a->path, b->path);
}

static int cmp_by_h4(const void *pa, const void *pb)
{
    const FileInfo *a = &g_fl->v[*(const size_t *)pa];
    const FileInfo *b = &g_fl->v[*(const size_t *)pb];
    int r = memcmp(a->h4, b->h4, SHA256_LEN);

    if (r)
        return r;
    if (a->size != b->size)
        return a->size > b->size ? -1 : 1;
    return strcmp(a->path, b->path);
}

static int cmp_by_path(const void *pa, const void *pb)
{
    const FileInfo *a = &g_fl->v[*(const size_t *)pa];
    const FileInfo *b = &g_fl->v[*(const size_t *)pb];

    return strcmp(a->path, b->path);
}

/* Exact duplicates: group files by size, hash each size-twin group with
 * SHA-256 and keep one file per identical-content group. */
static void find_duplicates(FileList *fl, const Options *opt, ScanStats *st)
{
    if (fl->len < 2)
        return;

    size_t *idx = xmalloc(fl->len * sizeof *idx);
    size_t n = 0;
    for (size_t i = 0; i < fl->len; i++)
        if (eligible(&fl->v[i]))
            idx[n++] = i;
    if (n < 2) {
        free(idx);
        return;
    }
    g_fl = fl;
    qsort(idx, n, sizeof *idx, cmp_by_size);

    size_t *grp = xmalloc(n * sizeof *grp);
    size_t i = 0;
    while (i < n) {
        size_t j = i + 1;
        while (j < n && fl->v[idx[j]].size == fl->v[idx[i]].size)
            j++;
        if (j - i >= 2) {
            for (size_t k = i; k < j; k++) {
                FileInfo *f = &fl->v[idx[k]];
                if (!f->hashed) {
                    f->hashed = true;
                    f->hash_ok = hash_file_full(f->path, f->hash);
                    if (!f->hash_ok) {
                        st->read_errors++;
                        warnx("cannot read %s: %s", f->path, strerror(errno));
                    }
                }
            }
            bool *used = xcalloc(j - i, sizeof *used);
            for (size_t a = i; a < j; a++) {
                if (used[a - i])
                    continue;
                used[a - i] = true;
                const FileInfo *fa = &fl->v[idx[a]];
                if (!fa->hash_ok)
                    continue;
                size_t gn = 0;
                grp[gn++] = idx[a];
                for (size_t b = a + 1; b < j; b++) {
                    if (used[b - i])
                        continue;
                    const FileInfo *fb = &fl->v[idx[b]];
                    if (fb->hash_ok &&
                        memcmp(fa->hash, fb->hash, SHA256_LEN) == 0) {
                        used[b - i] = true;
                        grp[gn++] = idx[b];
                    }
                }
                if (gn >= 2) {
                    size_t keep = grp[0];
                    for (size_t g = 1; g < gn; g++)
                        if (better_keeper(&fl->v[grp[g]], &fl->v[keep],
                                          opt->keep_newest))
                            keep = grp[g];
                    for (size_t g = 0; g < gn; g++) {
                        if (grp[g] == keep)
                            continue;
                        FileInfo *f = &fl->v[grp[g]];
                        f->doomed = true;
                        f->reason = RS_DUPLICATE;
                        f->keeper = keep;
                    }
                }
            }
            free(used);
        }
        i = j;
    }
    free(grp);
    free(idx);
}

typedef struct {
    long long size;
    unsigned char h4[SHA256_LEN];
    size_t idx;
} SmallEnt;

static int cmp_small(const void *pa, const void *pb)
{
    const SmallEnt *a = pa, *b = pb;

    if (a->size != b->size)
        return a->size < b->size ? -1 : 1;
    int r = memcmp(a->h4, b->h4, SHA256_LEN);
    if (r)
        return r;
    return a->idx < b->idx ? -1 : (a->idx > b->idx ? 1 : 0);
}

static void record_super(FileList *fl, size_t *super, size_t s, size_t l)
{
    if (super[s] == SIZE_MAX) {
        super[s] = l;
        return;
    }
    const FileInfo *cur = &fl->v[super[s]];
    const FileInfo *cand = &fl->v[l];
    if (cand->size > cur->size ||
        (cand->size == cur->size && better_keeper(cand, cur, false)))
        super[s] = l;
}

/* Truncated files: any file whose whole content is a strict byte prefix of
 * a larger file is an incomplete (cut-off) copy of it, whatever its name or
 * extension. The larger file always survives, so no data can be lost.
 *
 * Candidate pairs are found cheaply before doing any full comparison:
 *  - files >= 4 KiB: equal SHA-256 of the first 4 KiB is required
 *    (a prefix relation implies it), then the prefix is verified fully;
 *  - files < 4 KiB: for every larger file L, the SHA-256 of L's first s
 *    bytes is probed for each distinct small size s in a single pass and
 *    looked up in the (size, hash) table of the small files. */
static void find_truncated(FileList *fl, const Options *opt, ScanStats *st)
{
    if (fl->len < 2)
        return;

    size_t *idx = xmalloc(fl->len * sizeof *idx);
    size_t n = 0;
    for (size_t i = 0; i < fl->len; i++)
        if (eligible(&fl->v[i]))
            idx[n++] = i;
    if (n < 2) {
        free(idx);
        return;
    }

    /* Phase A: header hash (first min(size, HEADER_SIZE) bytes) of every
     * candidate file. */
    unsigned char hbuf[HEADER_SIZE];
    size_t *live = xmalloc(n * sizeof *live);
    size_t nl = 0;
    for (size_t k = 0; k < n; k++) {
        FileInfo *f = &fl->v[idx[k]];
        size_t want =
            f->size < HEADER_SIZE ? (size_t)f->size : (size_t)HEADER_SIZE;
        size_t got = 0;
        if (!read_header(f->path, hbuf, want, &got)) {
            f->excluded = true;
            st->read_errors++;
            warnx("cannot read %s: %s", f->path, strerror(errno));
            continue;
        }
        if (got != want) {
            f->excluded = true;
            warnx("skipping %s: file changed while scanning", f->path);
            continue;
        }
        sha256_buffer(hbuf, got, f->h4);
        f->h4_set = true;
        live[nl++] = idx[k];
    }
    free(idx);
    if (nl < 2) {
        free(live);
        return;
    }

    bool *done = xcalloc(fl->len, sizeof *done);
    size_t *super = xmalloc(fl->len * sizeof *super);
    for (size_t i = 0; i < fl->len; i++)
        super[i] = SIZE_MAX;

    /* Phase B: files >= HEADER_SIZE that share the same header hash. */
    size_t *big = xmalloc(nl * sizeof *big);
    size_t nb = 0;
    for (size_t k = 0; k < nl; k++)
        if (fl->v[live[k]].size >= HEADER_SIZE)
            big[nb++] = live[k];
    if (nb >= 2) {
        g_fl = fl;
        qsort(big, nb, sizeof *big, cmp_by_h4);
        size_t a = 0;
        while (a < nb) {
            size_t b = a + 1;
            while (b < nb &&
                   memcmp(fl->v[big[b]].h4, fl->v[big[a]].h4, SHA256_LEN) == 0)
                b++;
            /* Within a run sizes are descending, so the first verified
             * superset of a file is automatically its largest one. */
            for (size_t p = a; p < b; p++) {
                for (size_t q = p + 1; q < b; q++) {
                    size_t L = big[p], S = big[q];
                    if (done[S] || fl->v[S].size >= fl->v[L].size)
                        continue;
                    if (is_prefix_file(fl->v[S].path, fl->v[L].path,
                                       fl->v[S].size)) {
                        record_super(fl, super, S, L);
                        done[S] = true;
                    }
                }
            }
            a = b;
        }
    }
    free(big);

    /* Phase C: files < HEADER_SIZE, probed against every larger file. */
    SmallEnt *sm = xmalloc(nl * sizeof *sm);
    size_t ns = 0;
    for (size_t k = 0; k < nl; k++) {
        const FileInfo *f = &fl->v[live[k]];
        if (f->size < HEADER_SIZE) {
            sm[ns].size = f->size;
            memcpy(sm[ns].h4, f->h4, SHA256_LEN);
            sm[ns].idx = live[k];
            ns++;
        }
    }
    if (ns > 0) {
        qsort(sm, ns, sizeof *sm, cmp_small);

        long long *dsz = xmalloc(ns * sizeof *dsz);
        size_t nd = 0;
        for (size_t i = 0; i < ns; i++)
            if (i == 0 || sm[i].size != sm[i - 1].size)
                dsz[nd++] = sm[i].size;

        size_t *lidx = xmalloc(nl * sizeof *lidx);
        size_t nli = 0;
        for (size_t k = 0; k < nl; k++)
            if (fl->v[live[k]].size > dsz[0])
                lidx[nli++] = live[k];
        g_fl = fl;
        qsort(lidx, nli, sizeof *lidx, cmp_by_size_desc);

        sha256_ctx ctx;
        unsigned char ph[SHA256_LEN];
        for (size_t k = 0; k < nli; k++) {
            FileInfo *L = &fl->v[lidx[k]];
            long long maxprobe = dsz[nd - 1];
            long long want =
                L->size - 1 < maxprobe ? L->size - 1 : maxprobe;
            if (want > HEADER_SIZE - 1)
                want = HEADER_SIZE - 1;
            if (want < 1)
                continue;
            size_t got = 0;
            if (!read_header(L->path, hbuf, (size_t)want, &got) ||
                got != (size_t)want)
                continue; /* changed since phase A; already reported */
            sha256_init(&ctx);
            size_t pos = 0;
            for (size_t d = 0; d < nd; d++) {
                long long s = dsz[d];
                if (s > want)
                    break;
                sha256_update(&ctx, hbuf + pos, (size_t)(s - (long long)pos));
                pos = (size_t)s;
                sha256_snapshot(&ctx, ph);

                /* Binary-search the first small entry matching (s, ph). */
                size_t lo = 0, hi = ns, first = SIZE_MAX;
                while (lo < hi) {
                    size_t mid = lo + (hi - lo) / 2;
                    if (sm[mid].size < s) {
                        lo = mid + 1;
                    } else if (sm[mid].size > s) {
                        hi = mid;
                    } else {
                        int r = memcmp(sm[mid].h4, ph, SHA256_LEN);
                        if (r < 0)
                            lo = mid + 1;
                        else if (r > 0)
                            hi = mid;
                        else {
                            first = mid;
                            break;
                        }
                    }
                }
                if (first == SIZE_MAX)
                    continue;
                while (first > 0 && sm[first - 1].size == s &&
                       memcmp(sm[first - 1].h4, ph, SHA256_LEN) == 0)
                    first--;
                for (size_t m = first;
                     m < ns && sm[m].size == s &&
                     memcmp(sm[m].h4, ph, SHA256_LEN) == 0;
                     m++) {
                    size_t S = sm[m].idx;
                    if (S == lidx[k] || done[S])
                        continue;
                    if (is_prefix_file(fl->v[S].path, L->path, s)) {
                        record_super(fl, super, S, lidx[k]);
                        done[S] = true;
                    }
                }
            }
        }
        free(dsz);
        free(lidx);
    }
    free(sm);

    /* Mark every file with a verified superset as truncated, unless it was
     * modified very recently and may still be downloading. */
    time_t now = time(NULL);
    for (size_t i = 0; i < fl->len; i++) {
        FileInfo *f = &fl->v[i];
        if (super[i] == SIZE_MAX || f->doomed || f->excluded)
            continue;
        double age = difftime(now, f->mtime);
        if (age < (double)opt->min_age) {
            st->recent_cuts++;
            if (opt->verbose) {
                char ab[16];
                warnx("skipping recently modified truncated copy (%s old < "
                      "%lds), it may still be downloading: %s",
                      human_age(age, ab, sizeof ab), opt->min_age, f->path);
            }
            continue;
        }
        f->doomed = true;
        f->reason = RS_TRUNCATED;
        f->keeper = super[i];
    }

    free(done);
    free(super);
    free(live);
}

void analyze(FileList *fl, const Options *opt, ScanStats *st)
{
    mark_stale_partials(fl, opt, st);
    find_duplicates(fl, opt, st);
    find_truncated(fl, opt, st);
}

size_t *doomed_order(const FileList *fl, size_t *count)
{
    size_t *idx = xmalloc((fl->len ? fl->len : 1) * sizeof *idx);
    size_t n = 0;

    for (size_t i = 0; i < fl->len; i++)
        if (fl->v[i].doomed)
            idx[n++] = i;
    g_fl = fl;
    qsort(idx, n, sizeof *idx, cmp_by_path);
    *count = n;
    return idx;
}

size_t resolve_keeper(const FileList *fl, size_t k)
{
    for (int guard = 0; guard < 10000 && k != SIZE_MAX && k < fl->len;
         guard++) {
        const FileInfo *f = &fl->v[k];
        if (!f->doomed || f->keeper == SIZE_MAX)
            return k;
        k = f->keeper;
    }
    return SIZE_MAX;
}
