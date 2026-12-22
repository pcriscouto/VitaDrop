#include "mdns_packet.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define TYPE_A 1
#define TYPE_PTR 12
#define TYPE_TXT 16
#define TYPE_SRV 33
#define TYPE_ANY 255
#define ENUMERATION_NAME "_services._dns-sd._udp.local"

static uint16_t be16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }

int mdns_service_init(MdnsService *s, const char fingerprint[65], uint16_t port,
                      const char *ip) {
  memset(s, 0, sizeof *s);
  unsigned parts[4];
  char extra;
  if (strlen(fingerprint) != 64 ||
      sscanf(ip, "%u.%u.%u.%u%c", &parts[0], &parts[1], &parts[2], &parts[3], &extra) != 4)
    return -1;
  for (int i = 0; i < 4; i++) {
    if (parts[i] > 255)
      return -1;
    s->ip[i] = (uint8_t)parts[i];
  }
  /* The last four hex digits tell two consoles on one network apart. */
  const char *tail = fingerprint + 60;
  char upper[5];
  for (int i = 0; i < 4; i++)
    upper[i] = (char)(tail[i] >= 'a' && tail[i] <= 'f' ? tail[i] - 32 : tail[i]);
  upper[4] = 0;
  snprintf(s->instance, sizeof s->instance, "PS Vita (%s)", upper);
  snprintf(s->host, sizeof s->host, "vitadrop-%s", tail);
  s->port = port;
  snprintf(s->txt[0], sizeof s->txt[0], "v=3");
  snprintf(s->txt[1], sizeof s->txt[1], "fp=%s", fingerprint);
  /* Browsers report a known service again only when its TXT changes. Without
   * this, a new address after sleep, with no goodbye sent, goes unnoticed. */
  snprintf(s->txt[2], sizeof s->txt[2], "at=%s:%u", ip, (unsigned)port);
  s->txt_count = 3;
  return 0;
}

/* Reads a possibly compressed name as dotted text; advances *at past it. */
static int read_name(const uint8_t *p, size_t len, size_t *at, char *out, size_t cap) {
  size_t pos = *at, used = 0;
  bool jumped = false;
  int jumps = 0;
  for (;;) {
    if (pos >= len)
      return -1;
    uint8_t n = p[pos];
    if ((n & 0xc0) == 0xc0) {
      if (pos + 1 >= len || ++jumps > 16)
        return -1;
      if (!jumped)
        *at = pos + 2;
      jumped = true;
      pos = (size_t)((n & 0x3f) << 8 | p[pos + 1]);
      continue;
    }
    if (n & 0xc0)
      return -1;
    pos++;
    if (!n)
      break;
    if (pos + n > len || used + n + 2 > cap)
      return -1;
    if (used)
      out[used++] = '.';
    memcpy(out + used, p + pos, n);
    used += n;
    pos += n;
  }
  out[used] = 0;
  if (!jumped)
    *at = pos;
  return 0;
}

int mdns_parse_query(const uint8_t *p, size_t len, const MdnsService *s, MdnsQuery *q) {
  memset(q, 0, sizeof *q);
  if (len < 12)
    return -1;
  uint16_t flags = be16(p + 2);
  if (flags & 0x8000) /* a response, not a query */
    return 0;
  if ((flags >> 11) & 0xf)
    return 0;
  q->id = be16(p);
  int count = be16(p + 4);
  if (count > 32)
    return -1;
  char instance[160], host[80], name[256];
  snprintf(instance, sizeof instance, "%s.%s", s->instance, MDNS_SERVICE);
  snprintf(host, sizeof host, "%s.local", s->host);
  size_t at = 12;
  for (int i = 0; i < count; i++) {
    if (read_name(p, len, &at, name, sizeof name) < 0 || at + 4 > len)
      return -1;
    uint16_t type = be16(p + at), klass = be16(p + at + 2);
    at += 4;
    if (klass & 0x8000)
      q->unicast = true;
    if ((klass & 0x7fff) != 1 && (klass & 0x7fff) != 255)
      continue;
    bool any = type == TYPE_ANY;
    if (!strcasecmp(name, MDNS_SERVICE) && (any || type == TYPE_PTR))
      q->records |= MDNS_PTR;
    else if (!strcasecmp(name, instance)) {
      if (any || type == TYPE_SRV) q->records |= MDNS_SRV;
      if (any || type == TYPE_TXT) q->records |= MDNS_TXT;
    } else if (!strcasecmp(name, host) && (any || type == TYPE_A))
      q->records |= MDNS_A;
    else if (!strcasecmp(name, ENUMERATION_NAME) && (any || type == TYPE_PTR))
      q->records |= MDNS_ENUMERATION;
  }
  q->questions_end = at;
  q->question_count = count;
  return q->records ? 1 : 0;
}

typedef struct {
  uint8_t *b;
  size_t cap, pos;
  bool full;
} Writer;

static void put(Writer *w, const void *data, size_t n) {
  if (w->full || w->pos + n > w->cap) {
    w->full = true;
    return;
  }
  memcpy(w->b + w->pos, data, n);
  w->pos += n;
}
static void put16(Writer *w, uint16_t v) {
  uint8_t b[2] = {(uint8_t)(v >> 8), (uint8_t)v};
  put(w, b, 2);
}
static void put32(Writer *w, uint32_t v) {
  uint8_t b[4] = {(uint8_t)(v >> 24), (uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v};
  put(w, b, 4);
}
static void label(Writer *w, const char *text, size_t n) {
  if (!n || n > 63) {
    w->full = true;
    return;
  }
  uint8_t len = (uint8_t)n;
  put(w, &len, 1);
  put(w, text, n);
}
/* Writes dotted labels without the terminating zero. */
static void labels(Writer *w, const char *dotted) {
  while (*dotted) {
    const char *dot = strchr(dotted, '.');
    size_t n = dot ? (size_t)(dot - dotted) : strlen(dotted);
    label(w, dotted, n);
    dotted += n + (dot ? 1 : 0);
  }
}
static void end_name(Writer *w) { put(w, "", 1); }
static void service_name(Writer *w) { labels(w, MDNS_SERVICE); end_name(w); }
static void instance_name(Writer *w, const MdnsService *s) {
  label(w, s->instance, strlen(s->instance));
  service_name(w);
}
static void host_name(Writer *w, const MdnsService *s) {
  label(w, s->host, strlen(s->host));
  labels(w, "local");
  end_name(w);
}
/* Record header up to RDLENGTH; returns where RDLENGTH sits to patch it. */
static size_t record(Writer *w, uint16_t type, bool unique, uint32_t ttl) {
  put16(w, type);
  put16(w, (uint16_t)(1 | (unique ? 0x8000 : 0)));
  put32(w, ttl);
  size_t at = w->pos;
  put16(w, 0);
  return at;
}
static void finish_record(Writer *w, size_t at) {
  if (w->full)
    return;
  size_t n = w->pos - at - 2;
  w->b[at] = (uint8_t)(n >> 8);
  w->b[at + 1] = (uint8_t)n;
}

size_t mdns_build_response(const MdnsService *s, int records, const uint8_t *qp,
                           const MdnsQuery *q, uint32_t ttl, uint8_t *out, size_t cap) {
  bool legacy = q && qp;
  if (legacy && ttl > 10)
    ttl = 10;
  bool flush = !legacy;
  if (records & MDNS_PTR)
    records |= MDNS_SRV | MDNS_TXT | MDNS_A;
  if (records & MDNS_SRV)
    records |= MDNS_A;
  int answers = 0;
  for (int bit = 1; bit <= MDNS_ENUMERATION; bit <<= 1)
    if (records & bit)
      answers++;
  Writer w = {out, cap, 0, false};
  put16(&w, legacy ? q->id : 0);
  put16(&w, 0x8400);
  put16(&w, (uint16_t)(legacy ? q->question_count : 0));
  put16(&w, (uint16_t)answers);
  put16(&w, 0);
  put16(&w, 0);
  if (legacy)
    put(&w, qp + 12, q->questions_end - 12);
  if (records & MDNS_ENUMERATION) {
    labels(&w, ENUMERATION_NAME);
    end_name(&w);
    size_t at = record(&w, TYPE_PTR, false, ttl);
    service_name(&w);
    finish_record(&w, at);
  }
  if (records & MDNS_PTR) {
    service_name(&w);
    size_t at = record(&w, TYPE_PTR, false, ttl);
    instance_name(&w, s);
    finish_record(&w, at);
  }
  if (records & MDNS_SRV) {
    instance_name(&w, s);
    size_t at = record(&w, TYPE_SRV, flush, ttl);
    put16(&w, 0);
    put16(&w, 0);
    put16(&w, s->port);
    host_name(&w, s);
    finish_record(&w, at);
  }
  if (records & MDNS_TXT) {
    instance_name(&w, s);
    size_t at = record(&w, TYPE_TXT, flush, ttl);
    /* TXT strings may be up to 255 bytes, unlike the 63 of a name label. */
    for (int i = 0; i < s->txt_count; i++) {
      uint8_t n = (uint8_t)strlen(s->txt[i]);
      put(&w, &n, 1);
      put(&w, s->txt[i], n);
    }
    finish_record(&w, at);
  }
  if (records & MDNS_A) {
    host_name(&w, s);
    size_t at = record(&w, TYPE_A, flush, ttl);
    put(&w, s->ip, 4);
    finish_record(&w, at);
  }
  return w.full ? 0 : w.pos;
}
