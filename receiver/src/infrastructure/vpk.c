#include "vpk.h"
#include "../storage.h"
#include "package_head.h"
#include <ctype.h>
#include <mbedtls/sha1.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

#define DIRECTORY_MAX (16u * 1024u * 1024u)
#define TAIL (22 + 65535)
#define IN_SIZE (64u * 1024u)
#define OUT_SIZE (256u * 1024u)
#define SFO_MAX (64u * 1024u)
#define SPACE_RESERVE (32u * 1024u * 1024u)
#define PEEK 0x88

typedef struct {
  int fd;
  uint32_t start, length; /* of the central directory */
  unsigned count;
  unsigned char *directory, *in, *out;
  z_stream z;
  bool inflating;
} Zip;

typedef struct {
  char name[256];
  uint32_t crc, packed, size, offset;
  bool stored, folder;
} Entry;

static uint32_t le16(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8; }
static uint32_t le32(const unsigned char *p) { return le16(p) | le16(p + 2) << 16; }
static uint32_t be32(const unsigned char *p) {
  return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool read_at(int fd, uint32_t offset, void *data, size_t n) {
  if (vd_seek(fd, offset) < 0)
    return false;
  for (size_t done = 0; done < n;) {
    int k = vd_read(fd, (char *)data + done, n - done);
    if (k <= 0)
      return false;
    done += (size_t)k;
  }
  return true;
}

static void zip_close(Zip *z) {
  if (z->inflating)
    inflateEnd(&z->z);
  free(z->directory);
  free(z->in);
  free(z->out);
  if (z->fd >= 0)
    vd_close(z->fd);
}

static VpkResult zip_open(Zip *z, const char *path) {
  memset(z, 0, sizeof *z);
  z->fd = -1;
  int64_t size = vd_size(path);
  if (size < 22)
    return VPK_DAMAGED;
  if ((uint64_t)size > VD_MAX_FILE)
    return VPK_UNSUPPORTED;
  if ((z->fd = vd_open(path, VD_READ)) < 0)
    return VPK_IO;
  z->in = malloc(IN_SIZE);
  z->out = malloc(OUT_SIZE);
  uint32_t tail = size < TAIL ? (uint32_t)size : TAIL, base = (uint32_t)size - tail;
  unsigned char *end = malloc(tail);
  if (!z->in || !z->out || !end || !read_at(z->fd, base, end, tail)) {
    free(end);
    return VPK_IO;
  }
  VpkResult result = VPK_DAMAGED;
  for (uint32_t i = tail - 22 + 1; i-- > 0;) {
    const unsigned char *e = end + i;
    if (le32(e) != 0x06054b50 || le16(e + 20) != tail - i - 22)
      continue;
    z->count = le16(e + 10);
    z->length = le32(e + 12);
    z->start = le32(e + 16);
    if (le16(e + 4) || le16(e + 6) || le16(e + 8) != z->count || z->count == 0xffff ||
        z->start == 0xffffffff || z->length > DIRECTORY_MAX)
      result = VPK_UNSUPPORTED;
    else if (z->count && z->length <= base + i && z->start <= base + i - z->length)
      result = VPK_OK;
    break;
  }
  free(end);
  if (result != VPK_OK)
    return result;
  z->directory = malloc(z->length);
  if (!z->directory || !read_at(z->fd, z->start, z->directory, z->length))
    return VPK_IO;
  if (inflateInit2(&z->z, -MAX_WBITS) != Z_OK)
    return VPK_IO;
  z->inflating = true;
  return VPK_OK;
}

/* Only relative names, made of ordinary components. */
static bool name_is_safe(char *name, bool *folder) {
  size_t n = strlen(name);
  *folder = n && name[n - 1] == '/';
  if (*folder)
    name[--n] = 0;
  if (!n)
    return false;
  for (const char *p = name; *p; p++)
    if ((unsigned char)*p < 32 || *p == 127 || strchr("\\:*?\"<>|", *p))
      return false;
  for (const char *p = name;;) {
    const char *slash = strchr(p, '/');
    size_t length = slash ? (size_t)(slash - p) : strlen(p);
    if (!length || p[length - 1] == '.' || p[length - 1] == ' ') /* also . and .. */
      return false;
    if (!slash)
      return true;
    p = slash + 1;
  }
}

static VpkResult zip_next(const Zip *z, uint32_t *at, Entry *e) {
  const unsigned char *p = z->directory + *at;
  if (z->length - *at < 46 || le32(p) != 0x02014b50)
    return VPK_DAMAGED;
  uint32_t name = le16(p + 28), rest = name + le16(p + 30) + le16(p + 32);
  if (rest > z->length - *at - 46)
    return VPK_DAMAGED;
  uint32_t method = le16(p + 10);
  e->crc = le32(p + 16);
  e->packed = le32(p + 20);
  e->size = le32(p + 24);
  e->offset = le32(p + 42);
  e->stored = method == 0;
  if (le16(p + 8) & 1 || (method != 0 && method != 8) || e->size == 0xffffffff ||
      e->packed == 0xffffffff || e->offset == 0xffffffff)
    return VPK_UNSUPPORTED;
  if (!name || name >= sizeof e->name || memchr(p + 46, 0, name))
    return VPK_UNSAFE_NAME;
  memcpy(e->name, p + 46, name);
  e->name[name] = 0;
  if (!name_is_safe(e->name, &e->folder))
    return VPK_UNSAFE_NAME;
  /* A symbolic link would point wherever it wants. */
  if (p[5] == 3 && (le32(p + 38) >> 28) == 10)
    return VPK_UNSAFE_NAME;
  if ((e->folder && e->size) || (e->stored && e->packed != e->size) ||
      e->offset > z->start || e->packed > z->start - e->offset)
    return VPK_DAMAGED;
  *at += 46 + rest;
  return VPK_OK;
}

typedef bool (*Sink)(void *context, const unsigned char *data, size_t n);

/* Up to limit bytes of the entry; the checksum counts only for all of it. */
static VpkResult zip_read(Zip *z, const Entry *e, uint32_t limit, Sink sink, void *context) {
  unsigned char local[30];
  if (!read_at(z->fd, e->offset, local, sizeof local))
    return VPK_IO;
  uint64_t data = (uint64_t)e->offset + 30 + le16(local + 26) + le16(local + 28);
  if (le32(local) != 0x04034b50 || data + e->packed > z->start)
    return VPK_DAMAGED;
  uint32_t left = e->packed, made = 0, goal = limit < e->size ? limit : e->size;
  uint32_t crc = (uint32_t)crc32(0, NULL, 0);
  if (vd_seek(z->fd, data) < 0 || inflateReset(&z->z) != Z_OK)
    return VPK_IO;
  z->z.avail_in = 0;
  int status = Z_OK;
  while (made < goal) {
    if (!z->z.avail_in && left) {
      int n = vd_read(z->fd, z->in, left < IN_SIZE ? left : IN_SIZE);
      if (n <= 0)
        return VPK_IO;
      left -= (uint32_t)n;
      z->z.next_in = z->in;
      z->z.avail_in = (unsigned)n;
    }
    const unsigned char *bytes = z->out;
    uint32_t n;
    if (e->stored) {
      bytes = z->in;
      n = z->z.avail_in;
      z->z.avail_in = 0;
    } else {
      z->z.next_out = z->out;
      z->z.avail_out = OUT_SIZE;
      status = inflate(&z->z, Z_NO_FLUSH);
      n = OUT_SIZE - z->z.avail_out;
      if (status != Z_OK && status != Z_STREAM_END)
        return VPK_DAMAGED;
    }
    /* More than declared, or nothing at all with data still missing. */
    if (n > e->size - made || (!n && !left && !z->z.avail_in) || (status == Z_STREAM_END && made + n < goal))
      return VPK_DAMAGED;
    crc = (uint32_t)crc32(crc, bytes, n);
    made += n;
    if (n && !sink(context, bytes, n))
      return VPK_IO;
  }
  return limit < e->size || crc == e->crc ? VPK_OK : VPK_DAMAGED;
}

typedef struct {
  unsigned char *data;
  size_t length, capacity;
} Memory;
static bool to_memory(void *context, const unsigned char *data, size_t n) {
  Memory *m = context;
  if (n > m->capacity - m->length)
    n = m->capacity - m->length;
  memcpy(m->data + m->length, data, n);
  m->length += n;
  return true;
}

/* The text of one key, or false. Every offset is checked: this file, too,
 * comes from whoever made the VPK. */
static bool sfo_text(const unsigned char *d, size_t size, const char *key, char *out, size_t cap) {
  out[0] = 0;
  if (size < 20 || le32(d) != 0x46535000)
    return false;
  uint32_t keys = le32(d + 8), values = le32(d + 12), count = le32(d + 16);
  if (count > (size - 20) / 16 || keys > values || values > size)
    return false;
  for (uint32_t i = 0; i < count; i++) {
    const unsigned char *e = d + 20 + i * 16;
    uint32_t name = le16(e), length = le32(e + 4), at = le32(e + 12);
    if (name >= values - keys || at > size - values || length > size - values - at)
      return false;
    const char *text = (const char *)d + keys + name;
    if (!memchr(text, 0, values - keys - name))
      return false;
    if (strcmp(text, key) || e[3] != 2)
      continue;
    size_t n = strnlen((const char *)d + values + at, length);
    if (n >= cap)
      n = cap - 1;
    memcpy(out, d + values + at, n);
    out[n] = 0;
    return n > 0;
  }
  return false;
}

/* Fit for a JSON string and for one line of the screen. */
static void tidy(char *text) {
  size_t n = strlen(text);
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)text[i];
    size_t more = c < 0x80 ? 0 : c >= 0xc2 && c < 0xe0 ? 1 : c >= 0xe0 && c < 0xf0 ? 2 : c >= 0xf0 && c < 0xf5 ? 3 : 9;
    bool whole = more < 9 && i + more < n;
    for (size_t k = 1; whole && k <= more; k++)
      whole = ((unsigned char)text[i + k] & 0xc0) == 0x80;
    if (!whole)
      text[i] = '?';
    else if (c < 32 || c == 127)
      text[i] = ' ';
    else if (c == '"' || c == '\\')
      text[i] = '\'';
    else
      i += more;
  }
}

static bool title_id_valid(const char *id) {
  if (strlen(id) != 9)
    return false;
  for (int i = 0; i < 9; i++)
    if (!(id[i] >= 'A' && id[i] <= 'Z') && !isdigit((unsigned char)id[i]))
      return false;
  return true;
}
/* The system (NPXS), store games (PCS_) and PSP or PSM bases (NPX_), and this
 * app, which cannot be replaced while it runs. */
static bool title_protected(const char *id) {
  return !strncmp(id, "NPX", 3) || !strncmp(id, "PCS", 3) || !strcmp(id, "VDROP0001");
}

/* Homebrew signed for the ordinary sandbox carries this authority. */
static bool asks_full_access(const unsigned char *p, size_t n) {
  static const unsigned char safe[8] = {2, 0, 0, 0, 0, 0, 0, 0x2f};
  return n >= 4 && !memcmp(p, "SCE", 4) && (n < PEEK || memcmp(p + 0x80, safe, 8));
}

VpkResult vpk_inspect(const char *path, VpkInfo *info) {
  memset(info, 0, sizeof *info);
  Zip z;
  VpkResult result = zip_open(&z, path);
  unsigned char *sfo = NULL;
  size_t sfo_size = 0;
  bool eboot = false;
  uint32_t at = 0;
  for (unsigned i = 0; result == VPK_OK && i < z.count; i++) {
    Entry e;
    if ((result = zip_next(&z, &at, &e)) != VPK_OK || e.folder)
      continue;
    info->files++;
    info->bytes += e.size;
    /* The card ignores case, and so must these. */
    if (!strcasecmp(e.name, "sce_sys/param.sfo")) {
      if (sfo || e.size > SFO_MAX || !e.size) {
        result = VPK_DAMAGED;
        break;
      }
      if (!(sfo = malloc(e.size))) {
        result = VPK_IO;
        break;
      }
      Memory m = {sfo, 0, e.size};
      result = zip_read(&z, &e, e.size, to_memory, &m);
      sfo_size = m.length;
      continue;
    }
    unsigned char start[PEEK];
    Memory m = {start, 0, sizeof start};
    if (e.size && (result = zip_read(&z, &e, PEEK, to_memory, &m)) != VPK_OK)
      break;
    if (asks_full_access(start, m.length))
      info->full_access = true;
    if (!strcasecmp(e.name, "eboot.bin"))
      eboot = m.length >= 4 && !memcmp(start, "SCE", 4);
  }
  zip_close(&z);
  if (result == VPK_OK) {
    char id[16];
    if (!sfo || !eboot || !sfo_text(sfo, sfo_size, "TITLE_ID", id, sizeof id) || !title_id_valid(id))
      result = VPK_NOT_AN_APP;
    else {
      strcpy(info->title_id, id);
      if (!sfo_text(sfo, sfo_size, "TITLE", info->title, sizeof info->title))
        strcpy(info->title, id);
      tidy(info->title);
      sfo_text(sfo, sfo_size, "CONTENT_ID", info->content_id, sizeof info->content_id);
      if (title_protected(id))
        result = VPK_PROTECTED;
    }
  }
  free(sfo);
  return result;
}

typedef struct {
  int fd;
  uint64_t done, total, told;
  VpkProgress progress;
  void *context;
} Writer;
static bool to_file(void *context, const unsigned char *data, size_t n) {
  Writer *w = context;
  if (write_all(w->fd, data, n) < 0)
    return false;
  w->done += n;
  if (w->progress && w->done - w->told >= 1024 * 1024) {
    w->told = w->done;
    w->progress(w->context, w->done, w->total);
  }
  return true;
}

static bool make_folders(char *path, size_t root) {
  for (char *p = path + root + 1; (p = strchr(p, '/')); p++) {
    *p = 0;
    bool ok = vd_file_type(path) == 1 || vd_mkdir(path) >= 0;
    *p = '/';
    if (!ok)
      return false;
  }
  return true;
}

/* The digest the installer expects over parts of head.bin. */
static bool head_digest(const unsigned char *data, size_t n, unsigned char out[16]) {
  unsigned char sha[20], block[64] = {0};
  if (mbedtls_sha1(data, n, sha))
    return false;
  memcpy(block, sha + 4, 8);
  memcpy(block + 8, sha + 4, 8);
  memcpy(block + 16, sha + 12, 4);
  block[20] = sha[16];
  memcpy(block + 21, sha + 1, 3);
  memcpy(block + 24, block + 16, 8);
  if (mbedtls_sha1(block, sizeof block, sha))
    return false;
  memcpy(out, sha, 16);
  return true;
}

static VpkResult write_head(const char *folder, const VpkInfo *info) {
  char path[VD_PATH_MAX], id[48] = {0};
  unsigned char head[PACKAGE_HEAD_SIZE];
  int n = snprintf(path, sizeof path, "%s/sce_sys/package/head.bin", folder);
  if (n < 0 || n >= VD_PATH_MAX || !make_folders(path, strlen(folder)))
    return VPK_IO;
  if (vd_file_type(path) == 2)
    return VPK_OK; /* the VPK brought its own */
  if (*info->content_id)
    memcpy(id, info->content_id, sizeof id - 1);
  else
    snprintf(id, sizeof id, "EP9000-%s_00-0000000000000000", info->title_id);
  memcpy(head, package_head, sizeof head);
  memcpy(head + 0x30, id, sizeof id);
  uint32_t header = be32(head + 0xd0), at = be32(head + 8), length = be32(head + 0x10) - 64;
  uint32_t digest = be32(head + 0xd4), all = be32(head + 0xe8);
  if (header > sizeof head - 16 || at > sizeof head || length > sizeof head - at ||
      digest > sizeof head - 16 || all > sizeof head - 16 ||
      !head_digest(head, header, head + header) || !head_digest(head + at, length, head + digest) ||
      !head_digest(head, all, head + all))
    return VPK_IO;
  int fd = vd_open(path, VD_WRITE | VD_CREATE | VD_EXCLUSIVE | VD_PUBLIC);
  if (fd < 0)
    return VPK_IO;
  bool ok = write_all(fd, head, sizeof head) >= 0;
  return vd_close(fd) >= 0 && ok ? VPK_OK : VPK_IO;
}

VpkResult vpk_extract(const char *path, const char *folder, const VpkInfo *info,
                      VpkProgress progress, void *context) {
  Zip z;
  VpkResult result = zip_open(&z, path);
  uint64_t available;
  if (result == VPK_OK && vd_mkdir(folder) < 0)
    result = VPK_IO;
  if (result == VPK_OK && vd_free_space(folder, &available) >= 0 && available < info->bytes + SPACE_RESERVE)
    result = VPK_NO_SPACE;
  Writer w = {-1, 0, info->bytes, 0, progress, context};
  uint32_t at = 0;
  for (unsigned i = 0; result == VPK_OK && i < z.count; i++) {
    Entry e;
    char target[VD_PATH_MAX];
    if ((result = zip_next(&z, &at, &e)) != VPK_OK)
      break;
    int n = snprintf(target, sizeof target, "%s/%s%s", folder, e.name, e.folder ? "/" : "");
    if (n < 0 || n >= VD_PATH_MAX) {
      result = VPK_UNSAFE_NAME;
      break;
    }
    if (!make_folders(target, strlen(folder))) {
      result = VPK_IO;
      break;
    }
    if (e.folder)
      continue;
    if (w.done + e.size > w.total) { /* not the file that was inspected */
      result = VPK_DAMAGED;
      break;
    }
    /* Exclusive: two entries with one name would hide what was checked. */
    if ((w.fd = vd_open(target, VD_WRITE | VD_CREATE | VD_EXCLUSIVE | VD_PUBLIC)) < 0) {
      result = vd_file_type(target) ? VPK_DAMAGED : VPK_IO;
      break;
    }
    result = zip_read(&z, &e, e.size, to_file, &w);
    if (vd_close(w.fd) < 0 && result == VPK_OK)
      result = VPK_IO;
  }
  zip_close(&z);
  return result == VPK_OK ? write_head(folder, info) : result;
}
