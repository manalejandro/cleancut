#include "trash.h"
#include "util.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int mkdir_p(const char *path, mode_t mode)
{
    char *tmp = xstrdup(path);

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, mode) != 0 && errno != EEXIST) {
                free(tmp);
                return -1;
            }
            *p = '/';
        }
    }
    int r = (mkdir(tmp, mode) != 0 && errno != EEXIST) ? -1 : 0;
    if (r == 0)
        chmod(tmp, mode);
    free(tmp);
    return r;
}

bool trash_init(Trash *t)
{
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    char *base;

    if (xdg && *xdg == '/')
        base = xasprintf("%s/Trash", xdg);
    else if (home && *home)
        base = xasprintf("%s/.local/share/Trash", home);
    else
        return false;

    if (mkdir_p(base, 0700) != 0) {
        free(base);
        return false;
    }
    char *files = xasprintf("%s/files", base);
    char *info = xasprintf("%s/info", base);
    int r1 = mkdir_p(files, 0700);
    int r2 = mkdir_p(info, 0700);
    free(files);
    free(info);
    if (r1 != 0 || r2 != 0) {
        free(base);
        return false;
    }

    struct stat s;
    if (stat(base, &s) != 0) {
        free(base);
        return false;
    }
    t->dir = base;
    t->dev = s.st_dev;
    return true;
}

static char *uri_encode_path(const char *p)
{
    static const char hex[] = "0123456789ABCDEF";
    size_t n = strlen(p);
    char *out = xmalloc(n * 3 + 1);
    char *o = out;

    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)p[i];
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '/' || c == '~')
            *o++ = (char)c;
        else {
            *o++ = '%';
            *o++ = hex[c >> 4];
            *o++ = hex[c & 0x0f];
        }
    }
    *o = '\0';
    return out;
}

int trash_move(const Trash *t, const char *path, const struct stat *st,
               char **errmsg)
{
    *errmsg = NULL;
    if (st->st_dev != t->dev)
        return TRASH_XDEV;

    char *abs = realpath(path, NULL);
    if (!abs) {
        *errmsg = xasprintf("%s: %s", path, strerror(errno));
        return TRASH_ERR;
    }
    const char *slash = strrchr(abs, '/');
    const char *base = slash ? slash + 1 : abs;

    /* Pick a free name in files/ (and matching info/ name). */
    char *target = NULL, *infofile = NULL;
    for (int n = 2;; n++) {
        char *cand = (n == 2) ? xasprintf("%s/files/%s", t->dir, base)
                              : xasprintf("%s/files/%s.%d", t->dir, base, n);
        struct stat s;
        if (lstat(cand, &s) != 0) {
            target = cand;
            infofile = (n == 2)
                ? xasprintf("%s/info/%s.trashinfo", t->dir, base)
                : xasprintf("%s/info/%s.%d.trashinfo", t->dir, base, n);
            break;
        }
        free(cand);
        if (n > 100000) {
            free(abs);
            *errmsg = xstrdup("too many name collisions in trash directory");
            return TRASH_ERR;
        }
    }

    char *enc = uri_encode_path(abs);
    time_t now = time(NULL);
    struct tm tmv;
    localtime_r(&now, &tmv);
    char when[64];
    strftime(when, sizeof when, "%Y-%m-%dT%H:%M:%S", &tmv);

    int fd = open(infofile, O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (fd < 0) {
        *errmsg = xasprintf("%s: %s", infofile, strerror(errno));
        free(enc); free(abs); free(target); free(infofile);
        return TRASH_ERR;
    }
    FILE *f = fdopen(fd, "w");
    if (!f) {
        *errmsg = xasprintf("%s: %s", infofile, strerror(errno));
        close(fd);
        unlink(infofile);
        free(enc); free(abs); free(target); free(infofile);
        return TRASH_ERR;
    }
    fprintf(f, "[Trash Info]\nPath=%s\nDeletionDate=%s\n", enc, when);
    fclose(f);

    if (rename(abs, target) != 0) {
        *errmsg = xasprintf("cannot move %s to trash: %s", path, strerror(errno));
        unlink(infofile);
        free(enc); free(abs); free(target); free(infofile);
        return TRASH_ERR;
    }

    free(enc); free(abs); free(target); free(infofile);
    return TRASH_OK;
}
