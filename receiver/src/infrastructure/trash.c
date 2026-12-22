#include "trash.h"
#include "domain/remote_path.h"
#include "explorer.h"
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define DAY 86400u
/* A console whose battery ran flat wakes with an old date. A stamp from
 * before this is no stamp: 2024-01-01. */
#define PLAUSIBLE UINT64_C(1704067200)
#define PAGE 8
#define DEPTH_MAX 40

typedef struct {
  uint64_t deleted;
  char path[VD_PATH_MAX];
} Item;

static bool note_path(Storage *s, const char *id, const char *suffix, char out[VD_PATH_MAX]) {
  int n = snprintf(out, VD_PATH_MAX, "%s/trash-%s%s", s->state, id, suffix);
  return n > 0 && n < VD_PATH_MAX;
}
/* The folder holding trashed items on the volume of a remote path. */
static bool trash_folder(Storage *s, const char *remote, char out[VD_PATH_MAX]) {
  const char *colon = strchr(remote, ':');
  if (!colon) return false;
#ifdef __vita__
  (void)s;
  int n = snprintf(out, VD_PATH_MAX, "%.*s:/data/VitaDrop/trash", (int)(colon - remote), remote);
#else
  int n = snprintf(out, VD_PATH_MAX, "%s/explorer/%.*s/data/VitaDrop/trash", s->base, (int)(colon - remote), remote);
#endif
  return n > 0 && n < VD_PATH_MAX - 40;
}
static bool content_path(Storage *s, const char *id, const char *remote, char out[VD_PATH_MAX]) {
  if (!trash_folder(s, remote, out)) return false;
  size_t at = strlen(out);
  snprintf(out + at, VD_PATH_MAX - at, "/%s", id);
  return true;
}
static bool make_folder(const char *folder) {
  char path[VD_PATH_MAX];
  snprintf(path, sizeof path, "%s", folder);
  char *trash = strrchr(path, '/');
  *trash = 0;
  char *app = strrchr(path, '/');
  *app = 0;
  if (vd_mkdir(path) < 0) return false;
  *app = '/';
  if (vd_mkdir(path) < 0) return false;
  *trash = '/';
  return vd_mkdir(path) == 0;
}
static bool load(Storage *s, const char *id, Item *item) {
  char file[VD_PATH_MAX], text[VD_PATH_MAX + 64], *end;
  if (!valid_hex(id, 32) || !note_path(s, id, "", file)) return false;
  int n = load_bytes(file, (unsigned char *)text, sizeof text - 1);
  if (n < 6) return false;
  text[n] = 0;
  if (memcmp(text, "VDT1\n", 5) || text[n - 1] != '\n') return false;
  text[n - 1] = 0;
  if (!(end = strchr(text + 5, '\n'))) return false;
  *end = 0;
  if (!parse_u64(text + 5, &item->deleted) || strlen(end + 1) >= VD_PATH_MAX ||
      !remote_path_valid(end + 1, true)) return false;
  strcpy(item->path, end + 1);
  return true;
}
static int forget(Storage *s, const char *id) {
  char file[VD_PATH_MAX];
  if (note_path(s, id, ".seen", file) && vd_size(file) >= 0) vd_remove(file);
  if (!note_path(s, id, "", file) || vd_remove(file) < 0) return 500;
  return vd_sync_dir(s->state) < 0 ? 500 : 200;
}
/* When the item was trashed, or when it was first seen by a sane clock. */
static uint64_t since(Storage *s, const char *id, const Item *item, uint64_t now) {
  if (item->deleted >= PLAUSIBLE || now < PLAUSIBLE) return item->deleted;
  char file[VD_PATH_MAX], text[24] = {0};
  uint64_t seen;
  if (!note_path(s, id, ".seen", file)) return now;
  int n = load_bytes(file, (unsigned char *)text, sizeof text - 1);
  if (n > 0 && parse_u64(text, &seen)) return seen;
  if (vd_size(file) >= 0) vd_remove(file);
  n = snprintf(text, sizeof text, "%" PRIu64, now);
  save_new(file, text, (size_t)n);
  return now;
}
static int remove_tree(const char *path, int depth) {
  int type = vd_file_type(path);
  if (!type) return 0;
  if (type != 1) return vd_remove(path);
  if (depth > DEPTH_MAX) return -1;
  for (;;) {
    /* Reopened each time: removing entries while listing may skip some. */
    VDDirectory *dir = vd_directory_open(path);
    if (!dir) return -1;
    VDDirEntry entry;
    int result;
    /* Never follow the folder's links to itself and to its parent. */
    while ((result = vd_directory_next(dir, &entry)) > 0 &&
           (!strcmp(entry.name, ".") || !strcmp(entry.name, ".."))) {}
    vd_directory_close(dir);
    if (result < 0 || (result && (!*entry.name || strchr(entry.name, '/')))) return -1;
    if (!result) return vd_rmdir(path);
    char child[VD_PATH_MAX];
    int n = snprintf(child, sizeof child, "%s/%s", path, entry.name);
    if (n < 0 || n >= VD_PATH_MAX || remove_tree(child, depth + 1) < 0) return -1;
  }
}

int trash_delete_tree(const char *path) { return remove_tree(path, 0); }

int trash_put(Storage *s, const char *id, const char *remote, uint64_t now) {
  char local[VD_PATH_MAX], folder[VD_PATH_MAX], content[VD_PATH_MAX], note[VD_PATH_MAX];
  if (!valid_hex(id, 32)) return 400;
  int status = explorer_resolve(s, remote, true, local);
  /* A retry after a lost reply may find the parent gone too. */
  if (status != 200 && status != 404) return status;
  if (!trash_folder(s, remote, folder) || !content_path(s, id, remote, content) ||
      !note_path(s, id, "", note)) return 400;
  Item item;
  bool known = load(s, id, &item);
  if (known && strcmp(item.path, remote)) return 409;
  if (known && vd_file_type(content) != 0) return 200;
  if (status != 200) return status;
  int type = vd_file_type(local);
  if (!type) return 404;
  if (type < 0) return 409;
  if (type == 1) {
    /* data/ and its like hold the receiver itself and whole emulators. */
    const char *first = strchr(remote, '/');
    if (!first || !strchr(first + 1, '/') || !strcasecmp(remote, "ux0:/data/VitaDrop/received")) return 403;
  }
  if (!make_folder(folder)) return 500;
  if (!known) {
    if (vd_size(note) >= 0) vd_remove(note); /* a torn note never saw its move */
    char text[VD_PATH_MAX + 64];
    int n = snprintf(text, sizeof text, "VDT1\n%" PRIu64 "\n%s\n", now >= PLAUSIBLE ? now : 0, remote);
    if (n < 0 || (size_t)n >= sizeof text || save_new(note, text, (size_t)n) < 0 ||
        vd_sync_dir(s->state) < 0) return 500;
  }
  if (vd_rename_new(local, content) < 0) {
    forget(s, id);
    return 500;
  }
  return vd_sync_dir(folder) < 0 ? 500 : 200;
}

int trash_restore(Storage *s, const char *id) {
  Item item;
  char content[VD_PATH_MAX], local[VD_PATH_MAX], parent[VD_PATH_MAX];
  if (!load(s, id, &item) || !content_path(s, id, item.path, content) ||
      vd_file_type(content) == 0) return 404;
  strcpy(parent, item.path);
  char *last = strrchr(parent, '/');
  *last = 0;
  for (char *slash = strchr(parent, '/'); slash;) {
    slash = strchr(slash + 1, '/');
    if (slash) *slash = 0;
    int status = explorer_mkdir(s, parent);
    if (slash) *slash = '/';
    /* data/VitaDrop itself refuses changes, and exists. */
    if (status != 200 && status != 403) return status;
  }
  int status = explorer_resolve(s, item.path, true, local);
  if (status != 200) return status;
  if (vd_file_type(local) != 0) return 409;
  if (vd_rename_new(content, local) < 0) return 500;
  return forget(s, id);
}

int trash_remove(Storage *s, const char *id) {
  Item item;
  char content[VD_PATH_MAX], folder[VD_PATH_MAX];
  if (!load(s, id, &item) || !content_path(s, id, item.path, content) ||
      !trash_folder(s, item.path, folder)) return 404;
  /* A card out of the slot is not an empty trash. */
  if (vd_file_type(folder) != 1) return 409;
  if (remove_tree(content, 0) < 0) return 500;
  return forget(s, id);
}

/* Collects up to 16 ids, all of them or only the expired. */
static int collect(Storage *s, char ids[16][33], bool expired, uint64_t now) {
  VDDirectory *dir = vd_directory_open(s->state);
  if (!dir) return 0;
  VDDirEntry entry;
  int count = 0;
  while (count < 16 && vd_directory_next(dir, &entry) > 0) {
    Item item;
    if (strlen(entry.name) != 38 || strncmp(entry.name, "trash-", 6) || !load(s, entry.name + 6, &item)) continue;
    if (expired) {
      uint64_t from = since(s, entry.name + 6, &item, now);
      if (now < PLAUSIBLE || now < from || now - from < TRASH_DAYS * DAY) continue;
    }
    strcpy(ids[count++], entry.name + 6);
  }
  vd_directory_close(dir);
  return count;
}
static int sweep(Storage *s, bool expired, uint64_t now) {
  char ids[16][33];
  for (;;) {
    int count = collect(s, ids, expired, now), failed = 0;
    for (int i = 0; i < count; i++)
      if (trash_remove(s, ids[i]) != 200) failed++;
    if (failed) return 500; /* never loops over what will not go */
    if (count < 16) return 200;
  }
}
int trash_empty(Storage *s) { return sweep(s, false, 0); }
void trash_purge(Storage *s, uint64_t now) {
  if (now >= PLAUSIBLE) (void)sweep(s, true, now);
}

int trash_list(Storage *s, unsigned skip, uint64_t now, char *json, size_t cap) {
  VDDirectory *dir = vd_directory_open(s->state);
  if (!dir) return 500;
  size_t at = (size_t)snprintf(json, cap, "{\"entries\":[");
  VDDirEntry entry;
  unsigned seen = 0, count = 0;
  bool more = false;
  while (vd_directory_next(dir, &entry) > 0) {
    Item item;
    char content[VD_PATH_MAX], path[VD_PATH_MAX * 2];
    if (strlen(entry.name) != 38 || strncmp(entry.name, "trash-", 6)) continue;
    const char *id = entry.name + 6;
    if (!load(s, id, &item) || !content_path(s, id, item.path, content)) continue;
    int type = vd_file_type(content);
    if (type <= 0 || seen++ < skip) continue;
    if (count == PAGE) { more = true; break; }
    uint64_t from = since(s, id, &item, now), days = now > from && now >= PLAUSIBLE ? (now - from) / DAY : 0;
    hex_encode((const unsigned char *)item.path, strlen(item.path), path);
    int n = snprintf(json + at, cap - at,
                     "%s{\"id\":\"%s\",\"pathHex\":\"%s\",\"directory\":%s,\"size\":%" PRIu64 ",\"days\":%u}",
                     count ? "," : "", id, path, type == 1 ? "true" : "false",
                     type == 2 ? (uint64_t)vd_size(content) : 0,
                     days >= TRASH_DAYS ? 0 : (unsigned)(TRASH_DAYS - days));
    if (n < 0 || (size_t)n >= cap - at) { vd_directory_close(dir); return 500; }
    at += (size_t)n;
    count++;
  }
  vd_directory_close(dir);
  int n = snprintf(json + at, cap - at, "],\"next\":%u,\"more\":%s}", skip + count, more ? "true" : "false");
  return n < 0 || (size_t)n >= cap - at ? 500 : 200;
}
