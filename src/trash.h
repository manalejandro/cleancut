#ifndef TRASH_H
#define TRASH_H

#include <stdbool.h>
#include <sys/stat.h>
#include <sys/types.h>

/* Minimal freedesktop.org Trash specification support:
 * https://specifications.freedesktop.org/trash-spec/latest/ */

typedef struct {
    char *dir;   /* e.g. /home/user/.local/share/Trash */
    dev_t dev;   /* device the trash directory lives on */
} Trash;

enum trash_result {
    TRASH_OK = 0,
    TRASH_XDEV,   /* file is on another filesystem; caller may fall back */
    TRASH_ERR     /* *errmsg set; caller must free() it */
};

bool trash_init(Trash *t);
int trash_move(const Trash *t, const char *path, const struct stat *st,
               char **errmsg);

#endif /* TRASH_H */
