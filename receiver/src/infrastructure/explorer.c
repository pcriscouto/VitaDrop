#include "explorer.h"
#include "domain/remote_path.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

int explorer_resolve(Storage *storage, const char *remote, bool write, char out[VD_PATH_MAX]) {
  if (!remote_path_valid(remote, write)) return 403;
#ifdef __vita__
  int n = snprintf(out, VD_PATH_MAX, "%s", remote);
#else
  const char *colon = strchr(remote, ':');
  int n = snprintf(out, VD_PATH_MAX, "%s/explorer/%.*s%s", storage->base,
                   (int)(colon - remote), remote, colon + 1);
#endif
  if (n < 0 || n >= VD_PATH_MAX) return 400;
  // Refuse non-directory intermediate components, including host symlinks.
  char check[VD_PATH_MAX];
  strcpy(check, out);
  char *start = check;
#ifdef __vita__
  start = strchr(check, ':') + 1;
#else
  start = check + strlen(storage->base);
#endif
  for (char *slash = start; (slash = strchr(slash, '/')); slash++) {
    *slash = 0;
    if (vd_file_type(check) != 1) {
#ifdef __vita__
      if (slash == start) {
        VDDirectory *volume = vd_directory_open(check);
        if (!volume) return 404;
        vd_directory_close(volume);
      } else return 404;
#else
      return 404;
#endif
    }
    *slash = '/';
  }
  return 200;
}
int explorer_list(Storage *storage, const char *remote, unsigned skip, char *json, size_t cap) {
  char path[VD_PATH_MAX];
  int status = explorer_resolve(storage, remote, false, path);
  if (status != 200) return status;
  VDDirectory *dir = vd_directory_open(path);
  if (!dir) return 404;
  size_t at = (size_t)snprintf(json, cap, "{\"entries\":[");
  VDDirEntry entry;
  unsigned seen = 0, count = 0;
  int result;
  while ((result = vd_directory_next(dir, &entry)) > 0) {
    char child[VD_PATH_MAX];
    int n = snprintf(child, sizeof child, "%s/%s", remote, entry.name);
    if (n < 0 || (size_t)n >= sizeof child || !remote_path_valid(child, false)) continue;
    if (seen++ < skip) continue;
    if (count == 12) break;
    char encoded[513];
    hex_encode((const unsigned char *)entry.name, strlen(entry.name), encoded);
    n = snprintf(json + at, cap - at,
      "%s{\"nameHex\":\"%s\",\"directory\":%s,\"size\":%u,\"writable\":%s}",
      count ? "," : "", encoded, entry.directory ? "true" : "false",
      (unsigned)entry.size, remote_path_valid(child, true) ? "true" : "false");
    if (n < 0 || (size_t)n >= cap - at) { vd_directory_close(dir); return 500; }
    at += n;
    count++;
  }
  vd_directory_close(dir);
  if (result < 0) return 500;
  int n = snprintf(json + at, cap - at, "],\"next\":%u,\"more\":%s}", skip + count, result > 0 ? "true" : "false");
  return n < 0 || (size_t)n >= cap - at ? 500 : 200;
}
int explorer_mkdir(Storage *storage, const char *remote) {
  char path[VD_PATH_MAX];
  int status = explorer_resolve(storage, remote, true, path);
  if (status != 200) return status;
  if (vd_file_type(path) == 1) return 200;
  if (vd_file_type(path) != 0) return 409;
  return vd_mkdir(path) < 0 ? 500 : 200;
}

int explorer_info(Storage *storage, const char *remote, uint64_t *size, char hash[65]) {
  char path[VD_PATH_MAX];
  int status = explorer_resolve(storage, remote, false, path);
  if (status != 200) return status;
  if (vd_file_type(path) != 2) return 404;
  return storage_file_hash(path, size, hash) == 0 ? 200 : 500;
}
int explorer_read(Storage *storage, const char *remote, uint64_t offset, unsigned char *bytes, size_t capacity) {
  char path[VD_PATH_MAX];
  if (explorer_resolve(storage, remote, false, path) != 200 ||
      vd_file_type(path) != 2) return -1;
  int fd = vd_open(path, VD_READ);
  if (fd < 0) return -1;
  int n = vd_seek(fd, offset) == 0 ? vd_read(fd, bytes, capacity) : -1;
  vd_close(fd);
  return n;
}
static int parent_sync(const char *path) {
  char parent[VD_PATH_MAX];
  strcpy(parent, path);
  char *slash = strrchr(parent, '/');
  if (!slash) return -1;
  *slash = 0;
  return vd_sync_dir(parent);
}
int explorer_rmdir(Storage *s, const char *remote) {
  char path[VD_PATH_MAX];
  int status = explorer_resolve(s, remote, true, path);
  if (status != 200) return status;
  if (vd_file_type(path) != 1) return 404;
  if (vd_rmdir(path) < 0) return 409;
  return parent_sync(path) < 0 ? 500 : 200;
}
static bool has_hash(const char *path, const char *hash) {
  uint64_t size;
  char actual[65];
  return storage_file_hash(path, &size, actual) == 0 && !strcmp(hash, actual);
}
int explorer_mutate(Storage *s, const char *operation, const char *id,
                    const char *source, const char *target, const char *hash) {
  bool remove = !strcmp(operation, "delete");
  bool move = !strcmp(operation, "move");
  if (!remove && !move && strcmp(operation, "copy")) return 400;
  if (!valid_hex(id, 32) || !valid_hex(hash, 64)) return 400;
  char a[VD_PATH_MAX], b[VD_PATH_MAX], marker[VD_PATH_MAX], done[VD_PATH_MAX], signature[1500], old[1500];
  int status = explorer_resolve(s, source, remove || move, a);
  if (status != 200) return status;
  if (!remove) {
    status = explorer_resolve(s, target, true, b);
    if (status != 200) return status;
    if (!strcasecmp(a, b)) return 409;
  }
  int n = snprintf(marker, sizeof marker, "%s/op-%s", s->state, id);
  if (n < 0 || n >= VD_PATH_MAX) return 500;
  n = snprintf(done, sizeof done, "%s/op-%s.done", s->state, id);
  if (n < 0 || n >= VD_PATH_MAX) return 500;
  n = snprintf(signature, sizeof signature, "%s\n%s\n%s\n%s\n", operation, source, target, hash);
  if (n < 0 || (size_t)n >= sizeof signature) return 400;
  int previous = load_bytes(marker, (unsigned char *)old, sizeof old);
  if (previous >= 0) {
    if (previous != n || memcmp(old, signature, n)) return 409;
    if (vd_file_type(done) == 2) return 200;
  } else {
    if (vd_file_type(marker) != 0 || !has_hash(a, hash)) return 409;
    if (!remove && vd_file_type(b) != 0) return 409;
    if (save_new(marker, signature, n) < 0 || vd_sync_dir(s->state) < 0) return 500;
  }
  if (!remove && vd_file_type(b) == 0) {
    if (!has_hash(a, hash)) return 409;
    char temporary[VD_PATH_MAX];
    const char *slash = strrchr(b, '/');
    if (!slash) return 400;
    n = snprintf(temporary, sizeof temporary, "%.*s/.vitadrop-%s.copy", (int)(slash-b), b, id);
    if (n < 0 || n >= VD_PATH_MAX) return 400;
    if (vd_file_type(temporary) != 0 && vd_remove(temporary) < 0) return 500;
    int input = vd_open(a, VD_READ);
    if (input < 0) return 500;
    int output = vd_open(temporary, VD_WRITE | VD_CREATE | VD_EXCLUSIVE);
    if (output < 0) { vd_close(input); return 500; }
    unsigned char buffer[16384];
    int read_count, result = 0;
    while ((read_count = vd_read(input, buffer, sizeof buffer)) > 0)
      if (write_all(output, buffer, (size_t)read_count) < 0) { result = -1; break; }
    if (read_count < 0 || vd_sync(output) < 0) result = -1;
    if (vd_close(output) < 0) result = -1;
    vd_close(input);
    if (result || !has_hash(temporary, hash) || !has_hash(a, hash)) return 500;
    if (vd_move_new(temporary, b) < 0 || parent_sync(b) < 0) return 500;
  }
  if (!remove && !has_hash(b, hash)) return 409;
  if ((remove || move) && vd_file_type(a) != 0) {
    if (!has_hash(a, hash)) return 409;
    if (vd_remove(a) < 0) return 500;
  }
  if ((remove || move) && parent_sync(a) < 0) return 500;
  if (save_new(done, "ok", 2) < 0 || vd_sync_dir(s->state) < 0) return 500;
  return 200;
}
