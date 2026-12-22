#ifndef VITADROP_TRASH_H
#define VITADROP_TRASH_H
#include "storage.h"

/* Deleting from the iPhone needs no X on the console, so it must be
 * reversible: files and folders move to data/VitaDrop/trash on their own
 * volume and leave for good after TRASH_DAYS. The original path lives in
 * state/trash-<id>, written before the move. All return HTTP status codes. */
#define TRASH_DAYS 7
int trash_put(Storage *storage, const char *id, const char *remote, uint64_t now);
int trash_restore(Storage *storage, const char *id);
int trash_remove(Storage *storage, const char *id);
int trash_empty(Storage *storage);
int trash_list(Storage *storage, unsigned skip, uint64_t now, char *json, size_t capacity);
/* Removes what expired. now is Unix time in seconds. */
void trash_purge(Storage *storage, uint64_t now);
/* At once and for good; an absent path is a success. Never follows links. */
int trash_delete_tree(const char *path);
#endif
