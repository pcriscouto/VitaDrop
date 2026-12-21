#include "storage.h"
#include "domain/file_name.h"
#include "infrastructure/explorer.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <mbedtls/sha256.h>
#include <pthread.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int digit(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return -1;
}
bool valid_hex(const char *s, size_t n) {
  if (!s || strlen(s) != n)
    return false;
  for (size_t i = 0; i < n; i++)
    if (digit(s[i]) < 0)
      return false;
  return true;
}
void hex_encode(const unsigned char *d, size_t n, char *out) {
  const char *a = "0123456789abcdef";
  for (size_t i = 0; i < n; i++) {
    out[2 * i] = a[d[i] >> 4];
    out[2 * i + 1] = a[d[i] & 15];
  }
  out[2 * n] = 0;
}
int hex_decode(const char *s, unsigned char *out, size_t cap) {
  size_t n = strlen(s);
  if (n % 2 || n / 2 > cap || !valid_hex(s, n))
    return -1;
  for (size_t i = 0; i < n / 2; i++)
    out[i] = (digit(s[2 * i]) << 4) | digit(s[2 * i + 1]);
  return (int)(n / 2);
}
bool parse_u64(const char *s, uint64_t *out) {
  if (!s || !*s)
    return false;
  uint64_t n = 0;
  while (*s) {
    if (*s < '0' || *s > '9' || n > (UINT64_MAX - (unsigned)(*s - '0')) / 10)
      return false;
    n = n * 10 + (unsigned)(*s++ - '0');
  }
  *out = n;
  return true;
}
int write_all(int f, const void *p, size_t n) {
  size_t at = 0;
  while (at < n) {
    int k = vd_write(f, (const unsigned char *)p + at, n - at);
    if (k <= 0)
      return -1;
    at += (size_t)k;
  }
  return 0;
}
int load_bytes(const char *p, unsigned char *d, size_t n) {
  int f = vd_open(p, VD_READ);
  if (f < 0)
    return -1;
  size_t at = 0;
  int k = 0;
  while (at < n && (k = vd_read(f, d + at, n - at)) > 0)
    at += k;
  if (k < 0) {
    vd_close(f);
    return -1;
  }
  if (at == n) {
    unsigned char extra;
    if (vd_read(f, &extra, 1) != 0) {
      vd_close(f);
      return -1;
    }
  }
  vd_close(f);
  return (int)at;
}
int save_new(const char *p, const void *d, size_t n) {
  int f = vd_open(p, VD_WRITE | VD_CREATE | VD_EXCLUSIVE);
  if (f < 0)
    return -1;
  int r = write_all(f, d, n);
  if (!r && vd_sync(f) < 0)
    r = -1;
  if (vd_close(f) < 0)
    r = -1;
  if (r)
    vd_remove(p);
  return r;
}
static bool join(char *out, const char *dir, const char *name) {
  int n = snprintf(out, VD_PATH_MAX, "%s/%s", dir, name);
  return n > 0 && n < VD_PATH_MAX;
}
static bool path_for(Storage *s, const char *id, const char *suffix,
                     char *out) {
  char name[64];
  if (!valid_hex(id, 32))
    return false;
  snprintf(name, sizeof name, "%s.%s", id, suffix);
  return join(out, s->state, name);
}
static bool final_path(Storage *s, const Transfer *t, char *out) {
  if (*t->location)
    return explorer_resolve(s, t->location, false, out) == 200;
  if (*t->destination) {
    char folder[VD_PATH_MAX];
    if (explorer_resolve(s, t->destination, true, folder) != 200 ||
        vd_file_type(folder) != 1) return false;
    return join(out, folder, t->name);
  }
  char name[160];
  snprintf(name, sizeof name, "%s-%s", t->id, t->name);
  return join(out, s->received, name);
}
static bool partial_path(Storage *s, const Transfer *t, char *out) {
  if (!*t->destination) return path_for(s, t->id, "part", out);
  char folder[VD_PATH_MAX], name[64];
  if (explorer_resolve(s, t->destination, true, folder) != 200 ||
      vd_file_type(folder) != 1) return false;
  snprintf(name, sizeof name, ".vitadrop-%s.part", t->id);
  return join(out, folder, name);
}
static bool delivery_folder(Storage *s, const Transfer *t, char *folder) {
  if (!*t->destination) { strcpy(folder, s->received); return true; }
  return explorer_resolve(s, t->destination, true, folder) == 200 &&
         vd_file_type(folder) == 1;
}
/* Hashes of large files, keyed by path, size and modification stamp. Any edit
 * changes the stamp, so a file is read in full at most once per version. */
static char hash_cache[VD_PATH_MAX];
#define VD_CACHE_MIN (1024u * 1024u)
static bool cache_entry(const char *path, char *out, char *text, size_t cap, int64_t size) {
  unsigned char key[32];
  char name[40];
  uint64_t stamp;
  if (!*hash_cache || size < VD_CACHE_MIN || vd_mtime(path, &stamp) < 0 ||
      mbedtls_sha256((const unsigned char *)path, strlen(path), key, 0)) return false;
  hex_encode(key, 16, name);
  strcpy(name + 32, ".hash");
  if (!join(out, hash_cache, name)) return false;
  int n = snprintf(text, cap, "VC1\n%" PRIu64 "\n%" PRIu64 "\n%s\n", (uint64_t)size, stamp, path);
  return n > 0 && (size_t)n + 66 < cap;
}
static bool cache_lookup(const char *path, int64_t size, char hash[65]) {
  char p[VD_PATH_MAX], expected[VD_PATH_MAX + 120], stored[VD_PATH_MAX + 120];
  if (!cache_entry(path, p, expected, sizeof expected, size)) return false;
  size_t len = strlen(expected);
  int n = load_bytes(p, (unsigned char *)stored, sizeof stored - 1);
  if (n != (int)len + 65 || memcmp(stored, expected, len) || stored[len + 64] != '\n') return false;
  memcpy(hash, stored + len, 64);
  hash[64] = 0;
  return valid_hex(hash, 64);
}
static void cache_store(const char *path, int64_t size, const char *hash) {
  char p[VD_PATH_MAX], tmp[VD_PATH_MAX + 8], text[VD_PATH_MAX + 120];
  if (!cache_entry(path, p, text, sizeof text, size)) return;
  strcat(text, hash);
  strcat(text, "\n");
  snprintf(tmp, sizeof tmp, "%s.new", p);
  // Best effort: a missing entry only means the next query hashes again.
  if (vd_size(tmp) >= 0) vd_remove(tmp);
  if (save_new(tmp, text, strlen(text)) < 0) return;
  if (vd_size(p) >= 0) vd_remove(p);
  if (vd_move_new(tmp, p) < 0) vd_remove(tmp);
}
int storage_init(Storage *s, const char *base) {
  if (strlen(base) >= VD_PATH_MAX - 175)
    return -1;
  strcpy(s->base, base);
  if (!join(s->state, base, "state") || !join(s->received, base, "received"))
    return -1;
  if (vd_mkdir(base) || vd_mkdir(s->state) || vd_mkdir(s->received)) return -1;
  if (!join(hash_cache, s->state, "hashes") || vd_mkdir(hash_cache)) hash_cache[0] = 0;
  return 0;
}
static StorageHashObserver hash_observer;
static void *hash_context;
void storage_set_hash_observer(StorageHashObserver observer, void *context) {
  hash_observer = observer;
  hash_context = context;
}
#ifndef VD_HASH_CHUNK
#define VD_HASH_CHUNK (1024u * 1024u)
#endif
#define VD_HASH_REPORT (32ull * 1024u * 1024u)
/* The memory card and the CPU work at the same time: one thread reads the next
 * megabyte while the caller hashes the previous one. */
typedef struct {
  int fd, length[2];
  bool full[2], stop;
  unsigned char *buffer[2];
  pthread_mutex_t lock;
  pthread_cond_t changed;
} Reader;
static int read_fully(int fd, unsigned char *b, size_t cap) {
  size_t at = 0;
  while (at < cap) {
    int n = vd_read(fd, b + at, cap - at);
    if (n < 0) return -1;
    if (!n) break;
    at += (size_t)n;
  }
  return (int)at;
}
static void *reader_main(void *arg) {
  Reader *r = arg;
  for (int i = 0;; i ^= 1) {
    pthread_mutex_lock(&r->lock);
    while (r->full[i] && !r->stop) pthread_cond_wait(&r->changed, &r->lock);
    bool stop = r->stop;
    pthread_mutex_unlock(&r->lock);
    if (stop) return NULL;
    int n = read_fully(r->fd, r->buffer[i], VD_HASH_CHUNK);
    pthread_mutex_lock(&r->lock);
    r->length[i] = n;
    r->full[i] = true;
    pthread_cond_broadcast(&r->changed);
    pthread_mutex_unlock(&r->lock);
    if (n <= 0) return NULL;
  }
}
static int hash_stream(int fd, uint64_t expected, mbedtls_sha256_context *sha, bool report) {
  uint64_t total = 0;
  int r = 0;
  Reader reader = {.fd = fd};
  reader.buffer[0] = malloc(VD_HASH_CHUNK);
  reader.buffer[1] = malloc(VD_HASH_CHUNK);
  pthread_t thread;
  bool threaded = reader.buffer[0] && reader.buffer[1] &&
                  !pthread_mutex_init(&reader.lock, NULL);
  if (threaded && pthread_cond_init(&reader.changed, NULL)) {
    pthread_mutex_destroy(&reader.lock);
    threaded = false;
  }
  if (threaded && pthread_create(&thread, NULL, reader_main, &reader)) {
    pthread_cond_destroy(&reader.changed);
    pthread_mutex_destroy(&reader.lock);
    threaded = false;
  }
  if (threaded) {
    for (int i = 0;; i ^= 1) {
      pthread_mutex_lock(&reader.lock);
      while (!reader.full[i]) pthread_cond_wait(&reader.changed, &reader.lock);
      int n = reader.length[i];
      pthread_mutex_unlock(&reader.lock);
      if (n < 0) r = -1;
      if (n <= 0 || r) break;
      total += (unsigned)n;
      r = mbedtls_sha256_update(sha, reader.buffer[i], (size_t)n);
      if (report) hash_observer(hash_context, total, expected, false);
      pthread_mutex_lock(&reader.lock);
      reader.full[i] = false;
      pthread_cond_broadcast(&reader.changed);
      pthread_mutex_unlock(&reader.lock);
      if (n < (int)VD_HASH_CHUNK) break;
    }
    pthread_mutex_lock(&reader.lock);
    reader.stop = true;
    pthread_cond_broadcast(&reader.changed);
    pthread_mutex_unlock(&reader.lock);
    pthread_join(thread, NULL);
    pthread_cond_destroy(&reader.changed);
    pthread_mutex_destroy(&reader.lock);
  } else {
    static unsigned char fallback[16384];
    unsigned char *b = reader.buffer[0] ? reader.buffer[0] : fallback;
    size_t cap = reader.buffer[0] ? VD_HASH_CHUNK : sizeof fallback;
    int n;
    while (!r && (n = read_fully(fd, b, cap)) > 0) {
      total += (unsigned)n;
      r = mbedtls_sha256_update(sha, b, (size_t)n);
      if (report) hash_observer(hash_context, total, expected, false);
      if (n < (int)cap) break;
    }
    if (n < 0) r = -1;
  }
  free(reader.buffer[0]);
  free(reader.buffer[1]);
  return r || total != expected ? -1 : 0;
}
int storage_file_hash(const char *p, uint64_t *size, char hash[65]) {
  if (vd_file_type(p) != 2) return -1;
  int64_t expected = vd_size(p);
  if (expected < 0) return -1;
  if (cache_lookup(p, expected, hash)) {
    *size = (uint64_t)expected;
    return 0;
  }
  int f = vd_open(p, VD_READ);
  if (f < 0) return -1;
  bool report = hash_observer && (uint64_t)expected >= VD_HASH_REPORT;
  if (report) hash_observer(hash_context, 0, (uint64_t)expected, false);
  unsigned char digest[32];
  mbedtls_sha256_context sha;
  mbedtls_sha256_init(&sha);
  int r = mbedtls_sha256_starts(&sha, 0);
  if (!r) r = hash_stream(f, (uint64_t)expected, &sha, report);
  if (!r) r = mbedtls_sha256_finish(&sha, digest);
  mbedtls_sha256_free(&sha);
  vd_close(f);
  if (report) hash_observer(hash_context, (uint64_t)expected, (uint64_t)expected, true);
  if (r) return -1;
  hex_encode(digest, 32, hash);
  *size = (uint64_t)expected;
  cache_store(p, expected, hash);
  return 0;
}
static bool hash_matches(const char *p, const char *hash) {
  uint64_t size;
  char actual[65];
  return storage_file_hash(p, &size, actual) == 0 && !strcmp(hash, actual);
}
static bool backup_path(Storage *s, const Transfer *t, char *out) {
  char folder[VD_PATH_MAX], name[64];
  if (!delivery_folder(s, t, folder)) return false;
  snprintf(name, sizeof name, ".vitadrop-%s.backup", t->id);
  return join(out, folder, name);
}
static int matches(const char *p, const Transfer *t) {
  if (vd_file_type(p) != 2 || vd_size(p) != (int64_t)t->size) return 0;
  uint64_t size;
  char hash[65];
  if (storage_file_hash(p, &size, hash) < 0) return -1;
  return size == t->size && !strcmp(hash, t->hash);
}
/* A delivered file is hashed once. The seal (path, size, modification stamp)
 * lets later status queries skip rereading it; any change of the file, or a
 * move, invalidates the seal and the next query hashes it again. */
static bool seal_text(const Transfer *t, const char *final, char *out, size_t cap) {
  uint64_t stamp;
  int64_t size = vd_size(final);
  if (size < 0 || vd_mtime(final, &stamp) < 0) return false;
  int n = snprintf(out, cap, "VS1\n%" PRIu64 "\n%" PRIu64 "\n%s\n%s\n", (uint64_t)size, stamp, t->hash, final);
  return n > 0 && (size_t)n < cap;
}
static bool sealed(Storage *s, const Transfer *t, const char *final) {
  char p[VD_PATH_MAX], expected[1200], stored[1200];
  if (!path_for(s, t->id, "verified", p) || !seal_text(t, final, expected, sizeof expected)) return false;
  int n = load_bytes(p, (unsigned char *)stored, sizeof stored - 1);
  return n == (int)strlen(expected) && !memcmp(stored, expected, n);
}
static void seal(Storage *s, const Transfer *t, const char *final) {
  char p[VD_PATH_MAX], tmp[VD_PATH_MAX], text[1200];
  if (!path_for(s, t->id, "verified", p) || !path_for(s, t->id, "verified-new", tmp) ||
      !seal_text(t, final, text, sizeof text)) return;
  // Best effort: without a seal the next query simply hashes again.
  if (vd_size(tmp) >= 0) vd_remove(tmp);
  if (save_new(tmp, text, strlen(text)) < 0) return;
  if (vd_size(p) >= 0) vd_remove(p);
  if (vd_move_new(tmp, p) < 0) vd_remove(tmp);
}
/* Running hash of the bytes received so far. Two slots keep the state before
 * and after the newest block, so a crash between saving it and appending the
 * journal still leaves a slot that matches the journal's offset. */
typedef struct {
  char magic[8];
  uint32_t context_size;
  uint64_t offset[2];
  mbedtls_sha256_context context[2];
  unsigned char check[32];
} RunningHash;
static bool running_check(const RunningHash *h, unsigned char out[32]) {
  return mbedtls_sha256((const unsigned char *)h, offsetof(RunningHash, check), out, 0) == 0;
}
static bool running_load(Storage *s, const Transfer *t, uint64_t offset, mbedtls_sha256_context *out) {
  char p[VD_PATH_MAX];
  RunningHash h;
  unsigned char check[32];
  if (!path_for(s, t->id, "sha", p) ||
      load_bytes(p, (unsigned char *)&h, sizeof h) != (int)sizeof h ||
      memcmp(h.magic, "VDSHA1\n", 8) || h.context_size != sizeof h.context[0] ||
      !running_check(&h, check) || memcmp(check, h.check, 32)) return false;
  for (int i = 0; i < 2; i++)
    if (h.offset[i] == offset) {
      mbedtls_sha256_clone(out, &h.context[i]);
      return true;
    }
  return false;
}
static bool running_save(Storage *s, const Transfer *t, uint64_t before,
                         const mbedtls_sha256_context *old, uint64_t after,
                         const mbedtls_sha256_context *now) {
  char p[VD_PATH_MAX], tmp[VD_PATH_MAX];
  RunningHash h;
  memset(&h, 0, sizeof h);
  memcpy(h.magic, "VDSHA1\n", 8);
  h.context_size = sizeof h.context[0];
  h.offset[0] = before;
  h.offset[1] = after;
  memcpy(&h.context[0], old, sizeof *old);
  memcpy(&h.context[1], now, sizeof *now);
  if (!running_check(&h, h.check) || !path_for(s, t->id, "sha", p) ||
      !path_for(s, t->id, "sha-new", tmp)) return false;
  if (vd_size(tmp) >= 0) vd_remove(tmp);
  if (save_new(tmp, &h, sizeof h) < 0) return false;
  if (vd_size(p) >= 0 && vd_remove(p) < 0) return false;
  return vd_move_new(tmp, p) == 0;
}
static void running_forget(Storage *s, const Transfer *t) {
  char p[VD_PATH_MAX];
  if (path_for(s, t->id, "sha", p) && vd_size(p) >= 0) vd_remove(p);
}
static int meta(Storage *s, const char *id, Transfer *t) {
  char p[VD_PATH_MAX], b[1500], *save = NULL;
  if (!path_for(s, id, "meta", p))
    return 400;
  int n = load_bytes(p, (unsigned char *)b, sizeof b - 1);
  if (n < 0)
    return vd_size(p) < 0 ? 404 : 500;
  b[n] = 0;
  char *v = strtok_r(b, "\n", &save), *size = strtok_r(NULL, "\n", &save),
       *hash = strtok_r(NULL, "\n", &save), *name = strtok_r(NULL, "\n", &save);
  memset(t, 0, sizeof *t);
  strcpy(t->id, id);
  if (!v || (strcmp(v, "VD1") && strcmp(v, "VD2") && strcmp(v, "VD3")) || !parse_u64(size, &t->size) ||
      t->size > VD_MAX_FILE || !valid_hex(hash, 64) || !name)
    return 500;
  int z = hex_decode(name, (unsigned char *)t->name, VD_NAME_MAX);
  if (z < 1 || memchr(t->name, 0, z))
    return 500;
  t->name[z] = 0;
  if (!valid_name(t->name))
    return 500;
  strcpy(t->hash, hash);
  if (strcmp(v, "VD1")) {
    char *destination = strtok_r(NULL, "\n", &save);
    if (!destination) return 500;
    int len = hex_decode(destination, (unsigned char *)t->destination, sizeof t->destination - 1);
    if (len <= 0 || memchr(t->destination, 0, len)) return 500;
    t->destination[len] = 0;
    if (!strcmp(v, "VD3")) {
      char *replace = strtok_r(NULL, "\n", &save);
      if (!valid_hex(replace, 64)) return 500;
      strcpy(t->replace_hash, replace);
    }
  }
  if (strtok_r(NULL, "\n", &save)) return 500;
  char dedup_file[VD_PATH_MAX];
  if (path_for(s, id, "identical", dedup_file) && vd_file_type(dedup_file) == 2)
    t->identical = true;
  char location_file[VD_PATH_MAX];
  path_for(s, id, "location", location_file);
  int location_fd = vd_open(location_file, VD_READ);
  if (location_fd >= 0) {
    char line[VD_PATH_MAX * 2 + 1];
    size_t used = 0;
    char ch;
    while (vd_read(location_fd, &ch, 1) == 1) {
      if (ch == '\n') {
        line[used] = 0;
        char candidate[VD_PATH_MAX];
        int len = hex_decode(line, (unsigned char *)candidate, sizeof candidate - 1);
        if (len > 0 && !memchr(candidate, 0, len)) {
          candidate[len] = 0;
          strcpy(t->location, candidate);
        }
        used = 0;
      } else if (used < sizeof line - 1) line[used++] = ch;
      else break;
    }
    vd_close(location_fd);
  }
  return 200;
}
static int journal(Storage *s, Transfer *t, uint64_t *journal_end) {
  char p[VD_PATH_MAX], part[VD_PATH_MAX];
  path_for(s, t->id, "journal", p);
  if (!partial_path(s, t, part)) return 403;
  int fd = vd_open(p, VD_READ | VD_WRITE | VD_CREATE);
  if (fd < 0)
    return 500;
  uint64_t last = 0, end = 0;
  char b[34];
  for (;;) {
    size_t at = 0;
    while (at < 33) {
      int k = vd_read(fd, b + at, 33 - at);
      if (k < 0) {
        vd_close(fd);
        return 500;
      }
      if (!k)
        break;
      at += k;
    }
    if (!at)
      break;
    if (at != 33 || b[32] != '\n')
      break;
    b[32] = 0;
    char h[17];
    memcpy(h, b, 16);
    h[16] = 0;
    char *tail = b + 16;
    if (!valid_hex(h, 16) || !valid_hex(tail, 16))
      break;
    uint64_t val = strtoull(h, NULL, 16), inverse = strtoull(tail, NULL, 16);
    if ((val ^ inverse) != UINT64_MAX || val <= last || val > t->size ||
        val - last > VD_BLOCK_MAX)
      break;
    last = val;
    end += 33;
  }
  if (vd_size(p) != (int64_t)end &&
      (vd_truncate(fd, end) < 0 || vd_sync(fd) < 0)) {
    vd_close(fd);
    return 500;
  }
  if (vd_close(fd) < 0)
    return 500;
  int64_t actual = vd_size(part);
  if ((actual < 0 && last) || (actual >= 0 && (uint64_t)actual < last) ||
      (actual >= 0 && (uint64_t)actual > t->size))
    return 500;
  t->offset = last;
  if (journal_end)
    *journal_end = end;
  return 200;
}
int storage_get(Storage *s, const char *id, Transfer *t) {
  int r = meta(s, id, t);
  if (r != 200)
    return r;
  char p[VD_PATH_MAX];
  if (!final_path(s, t, p)) return 403;
  if (vd_size(p) >= 0) {
    bool known = sealed(s, t, p);
    int m = known ? 1 : matches(p, t);
    if (m == 1 && !known) seal(s, t, p);
    if (m != 1) {
      if (*t->replace_hash && hash_matches(p, t->replace_hash)) return journal(s, t, NULL);
      return m < 0 ? 500 : 409;
    }
    char folder[VD_PATH_MAX];
    if (*t->location) {
      strcpy(folder, p);
      char *slash = strrchr(folder, '/');
      if (!slash) return 500;
      *slash = 0;
    } else if (!delivery_folder(s, t, folder)) return 500;
    if (vd_sync_dir(folder) < 0) return 500;
    if (*t->replace_hash && !*t->location) {
      char backup[VD_PATH_MAX];
      if (!backup_path(s, t, backup)) return 500;
      if (vd_size(backup) >= 0 && (!hash_matches(backup, t->replace_hash) ||
          vd_remove(backup) < 0 || vd_sync_dir(folder) < 0)) return 500;
    }
    t->complete = true;
    t->offset = t->size;
    return 200;
  }
  if (*t->location) return 409;
  return journal(s, t, NULL);
}
int storage_create(Storage *s, const Transfer *in, Transfer *t) {
  int status = storage_get(s, in->id, t);
  if (status == 200) {
    if (t->size != in->size || strcmp(t->hash, in->hash) ||
        strcmp(t->name, in->name) || strcmp(t->destination, in->destination) || strcmp(t->replace_hash, in->replace_hash))
      return 409;
    return 200;
  }
  if (status != 404)
    return status;
  char folder[VD_PATH_MAX];
  if (!delivery_folder(s, in, folder)) return 403;
  uint64_t available;
  if (vd_free_space(folder, &available) < 0)
    return 500;
  if (available < in->size + 1048576)
    return 507;
  char p[VD_PATH_MAX], tmp[VD_PATH_MAX], j[VD_PATH_MAX], part[VD_PATH_MAX],
      final[VD_PATH_MAX];
  path_for(s, in->id, "meta", p);
  path_for(s, in->id, "new", tmp);
  path_for(s, in->id, "journal", j);
  if (!partial_path(s, in, part) || !final_path(s, in, final)) return 403;
  bool identical = *in->destination && vd_size(final) >= 0 && matches(final, in) == 1;
  if (vd_size(final) >= 0 && !identical) {
    if (!*in->replace_hash || !hash_matches(final, in->replace_hash)) return 409;
  } else if (*in->replace_hash && vd_size(final) < 0) return 409;
  if (vd_size(part) >= 0 || vd_size(j) >= 0)
    return 409;
  char name[VD_NAME_MAX * 2 + 1], b[1500];
  hex_encode((const unsigned char *)in->name, strlen(in->name), name);
  int n = snprintf(b, sizeof b, "VD1\n%u\n%s\n%s\n", (unsigned)in->size,
                   in->hash, name);
  if (*in->destination) {
    char dest[VD_PATH_MAX * 2 + 1];
    hex_encode((const unsigned char *)in->destination, strlen(in->destination), dest);
    if (*in->replace_hash)
      n = snprintf(b, sizeof b, "VD3\n%u\n%s\n%s\n%s\n%s\n", (unsigned)in->size, in->hash, name, dest, in->replace_hash);
    else n = snprintf(b, sizeof b, "VD2\n%u\n%s\n%s\n%s\n", (unsigned)in->size, in->hash, name, dest);
  }
  if (n <= 0 || (size_t)n >= sizeof b)
    return 500;
  if (vd_size(tmp) >= 0 && vd_remove(tmp) < 0)
    return 500;
  if (save_new(tmp, b, n) < 0 || vd_move_new(tmp, p) < 0 ||
      vd_sync_dir(s->state) < 0)
    return 500;
  if (identical) {
    char marker[VD_PATH_MAX];
    if (!path_for(s, in->id, "identical", marker) ||
        save_new(marker, "ok", 2) < 0 || vd_sync_dir(s->state) < 0) return 500;
  }
  return storage_get(s, in->id, t);
}
int storage_begin_block(Storage *s, Transfer *t, uint64_t offset, size_t count,
                        StorageBlock *block) {
  if (t->complete || offset != t->offset)
    return 409;
  if (!count || count > VD_BLOCK_MAX || count > t->size - offset)
    return 413;
  char folder[VD_PATH_MAX];
  if (!delivery_folder(s, t, folder)) return 403;
  uint64_t available;
  if (vd_free_space(folder, &available) < 0)
    return 500;
  if (available < count + 1048576)
    return 507;
  char p[VD_PATH_MAX];
  if (!partial_path(s, t, p)) return 403;
  int fd = vd_open(p, VD_READ | VD_WRITE | VD_CREATE);
  if (fd < 0)
    return 500;
  if (vd_seek(fd, offset) < 0) {
    vd_close(fd);
    return 500;
  }
  memset(block, 0, sizeof *block);
  block->fd = fd;
  block->start = offset;
  mbedtls_sha256_init(&block->before);
  mbedtls_sha256_init(&block->sha);
  if (offset == 0) {
    block->hashing = mbedtls_sha256_starts(&block->before, 0) == 0;
  } else {
    // Without a matching running hash (an older transfer), finishing rereads the file once.
    block->hashing = running_load(s, t, offset, &block->before);
  }
  if (block->hashing) mbedtls_sha256_clone(&block->sha, &block->before);
  return 200;
}
int storage_write_block(StorageBlock *block, const void *data, size_t len) {
  if (write_all(block->fd, data, len) < 0) return -1;
  if (block->hashing && mbedtls_sha256_update(&block->sha, data, len)) block->hashing = false;
  return 0;
}
void storage_abort_block(StorageBlock *block) {
  if (block->fd >= 0) vd_close(block->fd);
  block->fd = -1;
  mbedtls_sha256_free(&block->before);
  mbedtls_sha256_free(&block->sha);
}
int storage_commit_block(Storage *s, Transfer *t, StorageBlock *block, size_t count) {
  int r = vd_sync(block->fd);
  if (vd_close(block->fd) < 0)
    r = -1;
  block->fd = -1;
  bool hashing = block->hashing;
  if (hashing && !r)
    hashing = running_save(s, t, block->start, &block->before, block->start + count, &block->sha);
  mbedtls_sha256_free(&block->before);
  mbedtls_sha256_free(&block->sha);
  if (!hashing && !r) running_forget(s, t);
  char folder[VD_PATH_MAX];
  if (r < 0 || !delivery_folder(s, t, folder) || vd_sync_dir(folder) < 0 || vd_sync_dir(s->state) < 0)
    return 500;
  uint64_t end = 0;
  int status = journal(s, t, &end);
  if (status != 200)
    return status;
  uint64_t next = t->offset + count;
  char p[VD_PATH_MAX], b[34];
  path_for(s, t->id, "journal", p);
  int j = vd_open(p, VD_WRITE);
  if (j < 0)
    return 500;
  // The Vita's compact printf supports 32-bit conversion reliably. Encode a
  // 64-bit offset and its complement as four eight-digit hexadecimal words.
  uint64_t inverse = ~next;
  int formatted =
      snprintf(b, sizeof b, "%08x%08x%08x%08x\n", (unsigned)(next >> 32),
               (unsigned)next, (unsigned)(inverse >> 32), (unsigned)inverse);
  if (formatted != 33) {
    vd_close(j);
    return 500;
  }
  r = vd_seek(j, end) < 0 || write_all(j, b, 33) < 0 || vd_sync(j) < 0;
  if (r) {
    (void)vd_truncate(j, end);
    (void)vd_sync(j);
  }
  if (vd_close(j) < 0)
    r = 1;
  if (r)
    return 500;
  t->offset = next;
  return 200;
}
int storage_finish(Storage *s, Transfer *t) {
  if (t->complete)
    return 200;
  if (t->offset != t->size)
    return 409;
  char p[VD_PATH_MAX], f[VD_PATH_MAX];
  char folder[VD_PATH_MAX];
  if (!partial_path(s, t, p) || !final_path(s, t, f) || !delivery_folder(s, t, folder)) return 403;
  if (!t->size && vd_size(p) < 0) {
    if (save_new(p, "", 0) < 0 || vd_sync_dir(s->state) < 0)
      return 500;
  }
  int m = -2;
  mbedtls_sha256_context running;
  mbedtls_sha256_init(&running);
  if (vd_file_type(p) == 2 && vd_size(p) == (int64_t)t->size &&
      running_load(s, t, t->size, &running)) {
    // Every byte was hashed on arrival and synced to the card: no second pass.
    unsigned char digest[32];
    char hex[65];
    if (!mbedtls_sha256_finish(&running, digest)) {
      hex_encode(digest, 32, hex);
      m = !strcmp(hex, t->hash);
    }
  }
  mbedtls_sha256_free(&running);
  if (m == -2) m = matches(p, t);
  if (m != 1) {
    if (!m) running_forget(s, t);
    return m < 0 ? 500 : 422;
  }
  if (*t->replace_hash) {
    char backup[VD_PATH_MAX];
    if (!backup_path(s, t, backup)) return 500;
    if (vd_size(f) >= 0) {
      if (!hash_matches(f, t->replace_hash) || vd_size(backup) >= 0) return 409;
      if (vd_move_new(f, backup) < 0 || vd_sync_dir(folder) < 0) return 500;
    }
    if (!hash_matches(backup, t->replace_hash)) return 409;
  } else if (vd_size(f) >= 0) return 409;
  if (vd_move_new(p, f) < 0 || vd_sync_dir(folder) < 0 ||
      vd_sync_dir(s->state) < 0)
    return 500;
  // The partial was hashed just before the verified rename and synced above.
  // A later independent query still revalidates the physical file if needed.
  if (*t->replace_hash) {
    char backup[VD_PATH_MAX];
    if (!backup_path(s, t, backup) || !hash_matches(backup, t->replace_hash) ||
        vd_remove(backup) < 0 || vd_sync_dir(folder) < 0)
      return 500;
  }
  t->complete = true;
  seal(s, t, f);
  cache_store(f, (int64_t)t->size, t->hash);
  running_forget(s, t);
  return 200;
}
int storage_delete(Storage *s, const char *id) {
  if (!valid_hex(id, 32))
    return 400;
  char p[VD_PATH_MAX];
  Transfer t;
  if (meta(s, id, &t) == 200) {
    if (*t.location) return 409;
    if (!final_path(s, &t, p)) return 403;
    if (vd_size(p) >= 0 && (sealed(s, &t, p) || matches(p, &t) == 1))
      return 409;
    if (*t.destination) {
      char folder[VD_PATH_MAX];
      if (!delivery_folder(s, &t, folder)) return 403;
      if (*t.replace_hash) {
        char backup[VD_PATH_MAX], final[VD_PATH_MAX];
        if (!backup_path(s, &t, backup) || !final_path(s, &t, final)) return 403;
        if (vd_size(backup) >= 0) {
          if (!hash_matches(backup, t.replace_hash) || vd_size(final) >= 0) return 409;
          if (vd_move_new(backup, final) < 0 || vd_sync_dir(folder) < 0) return 500;
        }
      }
      if (!partial_path(s, &t, p)) return 403;
      if (vd_size(p) >= 0 && (vd_remove(p) < 0 || vd_sync_dir(folder) < 0))
        return 500;
    }
  }
  // A damaged journal/manifest may be discarded. Never touch the received
  // directory.
  const char *files[] = {"part", "journal", "meta", "new", "identical", "verified", "verified-new", "sha", "sha-new"};
  for (int i = 0; i < 9; i++) {
    path_for(s, id, files[i], p);
    if (vd_size(p) >= 0 && vd_remove(p) < 0)
      return 500;
  }
  return vd_sync_dir(s->state) < 0 ? 500 : 200;
}

int storage_relocate(Storage *s, const char *id, const char *remote) {
  Transfer t;
  int status = meta(s, id, &t);
  if (status != 200) return status;
  char actual[VD_PATH_MAX], file[VD_PATH_MAX], line[VD_PATH_MAX * 2 + 2];
  if (explorer_resolve(s, remote, false, actual) != 200 || matches(actual, &t) != 1)
    return 409;
  if (!path_for(s, id, "location", file)) return 400;
  int fd = vd_open(file, VD_READ | VD_WRITE | VD_CREATE);
  if (fd < 0) return 500;
  // Recover a torn final record before appending a new location.
  uint64_t end = 0, pos = 0;
  char ch;
  int result;
  while ((result = vd_read(fd, &ch, 1)) == 1) {
    pos++;
    if (ch == '\n') end = pos;
  }
  if (result < 0 || vd_truncate(fd, end) < 0 || vd_seek(fd, end) < 0) {
    vd_close(fd); return 500;
  }
  hex_encode((const unsigned char *)remote, strlen(remote), line);
  strcat(line, "\n");
  result = write_all(fd, line, strlen(line)) || vd_sync(fd) < 0;
  if (vd_close(fd) < 0) result = 1;
  return result || vd_sync_dir(s->state) < 0 ? 500 : 200;
}
