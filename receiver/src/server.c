#include "server.h"
#include "domain/session.h"
#include "infrastructure/explorer.h"
#include "infrastructure/trash.h"
#include "infrastructure/installer.h"
#include <inttypes.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecp.h>
#include <mbedtls/ssl_ciphersuites.h>
#include <mbedtls/entropy.h>
#include <mbedtls/pk.h>
#include <mbedtls/sha256.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define HEADER_MAX 8192
#ifndef VD_READ_CHUNK
#define VD_READ_CHUNK (256 * 1024)
#endif
#define PAIR_LIFETIME_MS 300000
#define CONFIRMATION_LIFETIME_MS 90000
/* A button already on its way down cannot accept what just appeared. */
#define CONFIRMATION_GUARD_MS 700
struct Server {
  Storage storage;
  ManagementSession session;
  mbedtls_ssl_config config;
  mbedtls_x509_crt cert;
  mbedtls_pk_context key;
  mbedtls_entropy_context entropy;
  mbedtls_ctr_drbg_context drbg;
  pthread_mutex_t lock, operations;
  Snapshot view;
  int listener, active_socket, decision;
  bool stop, auto_confirm, listener_lost;
  uint16_t port;
  uint64_t pair_lifetime_ms;
  char fingerprint[65], secret[65], token[65];
};
typedef struct {
  int socket;
  uint64_t deadline;
  mbedtls_ssl_context ssl;
} Connection;
typedef struct {
  char method[8], path[96], auth[80], name[241], size[32], hash[65], replace_hash[65], offset[32];
  char remote_path[1025], target_path[1025], operation[16], operation_id[33];
  uint64_t length;
  bool has_length;
} Request;

int mbedtls_hardware_poll(void *ctx, unsigned char *out, size_t n,
                          size_t *olen) {
  (void)ctx;
  *olen = 0;
  if (vd_random(out, n) < 0)
    return -1;
  *olen = n;
  return 0;
}
static void path(Server *s, const char *name, char out[VD_PATH_MAX]) {
  snprintf(out, VD_PATH_MAX, "%s/%s", s->storage.base, name);
}
static int random_hex(char out[65]) {
  unsigned char bytes[32];
  if (vd_random(bytes, sizeof bytes) < 0)
    return -1;
  hex_encode(bytes, 32, out);
  return 0;
}
static bool equal_secret(const char *a, const char *b) {
  if (strlen(a) != 64 || strlen(b) != 64)
    return false;
  unsigned char diff = 0;
  for (int i = 0; i < 64; i++)
    diff |= (unsigned char)(a[i] ^ b[i]);
  return diff == 0;
}
static int generate_cert(Server *s, const char *identity_path,
                         const char *temp_path) {
  mbedtls_x509write_cert w;
  mbedtls_x509write_crt_init(&w);
  unsigned char der[1024], key[512], serial[16] = {0};
  int r =
      mbedtls_pk_setup(&s->key, mbedtls_pk_info_from_type(MBEDTLS_PK_ECKEY));
  if (!r)
    r = mbedtls_ecp_gen_key(MBEDTLS_ECP_DP_SECP256R1, mbedtls_pk_ec(s->key),
                            mbedtls_ctr_drbg_random, &s->drbg);
  if (!r)
    r = vd_random(serial, sizeof serial);
  serial[0] = (serial[0] & 0x7f) | 1;
  mbedtls_x509write_crt_set_version(&w, MBEDTLS_X509_CRT_VERSION_3);
  mbedtls_x509write_crt_set_md_alg(&w, MBEDTLS_MD_SHA256);
  mbedtls_x509write_crt_set_subject_key(&w, &s->key);
  mbedtls_x509write_crt_set_issuer_key(&w, &s->key);
  if (!r)
    r = mbedtls_x509write_crt_set_subject_name(&w, "CN=VitaDrop");
  if (!r)
    r = mbedtls_x509write_crt_set_issuer_name(&w, "CN=VitaDrop");
  if (!r)
    r = mbedtls_x509write_crt_set_serial_raw(&w, serial, sizeof serial);
  if (!r)
    r = mbedtls_x509write_crt_set_validity(&w, "20200101000000",
                                           "20491231235959");
  if (!r)
    r = mbedtls_x509write_crt_set_basic_constraints(&w, 0, -1);
  if (!r)
    r = mbedtls_x509write_crt_set_key_usage(&w,
                                            MBEDTLS_X509_KU_DIGITAL_SIGNATURE);
  int n = r < 0 ? r
                : mbedtls_x509write_crt_der(&w, der, sizeof der,
                                            mbedtls_ctr_drbg_random, &s->drbg);
  int k = n < 0 ? n : mbedtls_pk_write_key_der(&s->key, key, sizeof key);
  mbedtls_x509write_crt_free(&w);
  if (n <= 0 || k <= 0)
    return n < 0 ? n : k < 0 ? k : -1;
  unsigned char identity[1544] = {'V', 'D', 'I', '1'};
  identity[4] = n >> 8;
  identity[5] = n & 255;
  identity[6] = k >> 8;
  identity[7] = k & 255;
  memcpy(identity + 8, der + sizeof der - n, n);
  memcpy(identity + 8 + n, key + sizeof key - k, k);
  if (vd_size(temp_path) >= 0 && vd_remove(temp_path) < 0)
    return -1;
  if (save_new(temp_path, identity, 8 + n + k) < 0 ||
      vd_move_new(temp_path, identity_path) < 0 ||
      vd_sync_dir(s->storage.base) < 0)
    return -1;
  return mbedtls_x509_crt_parse_der(&s->cert, der + sizeof der - n, n);
}
static int setup_identity(Server *s) {
  char file[VD_PATH_MAX], temp[VD_PATH_MAX];
  path(s, "identity.bin", file);
  path(s, "identity.new", temp);
  unsigned char identity[1544], digest[32];
  int len = load_bytes(file, identity, sizeof identity);
  if (len < 0 && vd_size(file) < 0) {
    vd_error_reset();
    int result = generate_cert(s, file, temp);
    if (result < 0)
      return result;
  } else {
    if (len < 8 || memcmp(identity, "VDI1", 4))
      return -1;
    unsigned n = (unsigned)identity[4] * 256 + identity[5];
    unsigned k = (unsigned)identity[6] * 256 + identity[7];
    if (!n || n > 1024 || !k || k > 512 || 8 + n + k != (unsigned)len ||
        mbedtls_x509_crt_parse_der(&s->cert, identity + 8, n) ||
        mbedtls_pk_parse_key(&s->key, identity + 8 + n, k, NULL, 0,
                             mbedtls_ctr_drbg_random, &s->drbg) ||
        mbedtls_pk_check_pair(&s->cert.pk, &s->key, mbedtls_ctr_drbg_random,
                              &s->drbg))
      return -1;
  }
  if (mbedtls_sha256(s->cert.raw.p, s->cert.raw.len, digest, 0))
    return -1;
  hex_encode(digest, 32, s->fingerprint);
  return 0;
}
static int setup_tls(Server *s, const char **stage) {
  mbedtls_ssl_config_init(&s->config);
  mbedtls_x509_crt_init(&s->cert);
  mbedtls_pk_init(&s->key);
  mbedtls_entropy_init(&s->entropy);
  mbedtls_ctr_drbg_init(&s->drbg);
  const char tag[] = "VitaDrop receiver";
  *stage = "Gerador aleatorio TLS";
  int r = mbedtls_ctr_drbg_seed(&s->drbg, mbedtls_entropy_func, &s->entropy,
                                (const unsigned char *)tag, sizeof tag);
  if (r)
    return r;
  *stage = "Identidade TLS";
  r = setup_identity(s);
  if (r)
    return r;
  *stage = "Configuracao TLS";
  r = mbedtls_ssl_config_defaults(&s->config, MBEDTLS_SSL_IS_SERVER,
                                  MBEDTLS_SSL_TRANSPORT_STREAM,
                                  MBEDTLS_SSL_PRESET_DEFAULT);
  if (r)
    return r;
  mbedtls_ssl_conf_min_tls_version(&s->config, MBEDTLS_SSL_VERSION_TLS1_2);
  mbedtls_ssl_conf_max_tls_version(&s->config, MBEDTLS_SSL_VERSION_TLS1_2);
  // The Vita's Cortex-A9 has no AES instructions; ChaCha20-Poly1305 is several
  // times cheaper per byte in software. The server's order wins the negotiation.
  static const int suites[] = {
      MBEDTLS_TLS_ECDHE_ECDSA_WITH_CHACHA20_POLY1305_SHA256,
      MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256,
      MBEDTLS_TLS_ECDHE_ECDSA_WITH_AES_256_GCM_SHA384, 0};
  mbedtls_ssl_conf_ciphersuites(&s->config, suites);
  mbedtls_ssl_conf_rng(&s->config, mbedtls_ctr_drbg_random, &s->drbg);
  return mbedtls_ssl_conf_own_cert(&s->config, &s->cert, &s->key);
}
static int refresh_locked(Server *s) {
  if (random_hex(s->secret) < 0)
    return -1;
  s->view.pair_expiry_ms = vd_now_ms() + s->pair_lifetime_ms;
  snprintf(s->view.qr, sizeof s->view.qr,
           "vitadrop://pair?host=%s&port=%u&fp=%s&secret=%s&v=1", s->view.ip,
           s->port, s->fingerprint, s->secret);
  return 0;
}
// A completed 65-byte record commits one credential; a torn tail never erases
// the last pairing.
static int token_journal(Server *s, const char *next) {
  char file[VD_PATH_MAX];
  path(s, "client.tokens", file);
  int fd = vd_open(file, VD_READ | VD_WRITE | VD_CREATE);
  if (fd < 0)
    return -1;
  char line[65], last[65] = {0};
  uint64_t end = 0;
  for (;;) {
    size_t at = 0;
    while (at < sizeof line) {
      int n = vd_read(fd, line + at, sizeof line - at);
      if (n < 0) {
        vd_close(fd);
        return -1;
      }
      if (!n)
        break;
      at += n;
    }
    if (at != sizeof line || line[64] != '\n')
      break;
    line[64] = 0;
    if (!valid_hex(line, 64))
      break;
    memcpy(last, line, 65);
    end += sizeof line;
  }
  if (vd_size(file) != (int64_t)end &&
      (vd_truncate(fd, end) < 0 || vd_sync(fd) < 0)) {
    vd_close(fd);
    return -1;
  }
  if (!next) {
    memcpy(s->token, last, sizeof last);
    int result = vd_sync(fd);
    if (vd_close(fd) < 0)
      result = -1;
    return result < 0 || vd_sync_dir(s->storage.base) < 0 ? -1 : 0;
  }
  memcpy(line, next, 64);
  line[64] = '\n';
  int result = vd_seek(fd, end) < 0 || write_all(fd, line, sizeof line) < 0 ||
               vd_sync(fd) < 0;
  if (result) {
    (void)vd_truncate(fd, end);
    (void)vd_sync(fd);
  }
  if (vd_close(fd) < 0)
    result = 1;
  return result || vd_sync_dir(s->storage.base) < 0 ? -1 : 0;
}
/* Trust is the X pressed on the Vita, kept on the card so the iPhone is not
 * asked again on every launch, and the doorbell plugin uses it as its key. It is bound to the
 * current token by its digest: a new pairing or a revocation ends it. */
static void token_digest(const char *token, char out[65]) {
  unsigned char digest[32];
  if (!valid_hex(token, 64) ||
      mbedtls_sha256((const unsigned char *)token, 64, digest, 0)) {
    out[0] = 0;
    return;
  }
  hex_encode(digest, 32, out);
}
static bool trust_load(Server *s) {
  char file[VD_PATH_MAX], stored[65] = {0}, expected[65];
  path(s, "trust.state", file);
  token_digest(s->token, expected);
  int n = load_bytes(file, (unsigned char *)stored, 64);
  return n == 64 && *expected && equal_secret(stored, expected);
}
static int trust_save(Server *s, bool trusted) {
  char file[VD_PATH_MAX], digest[65];
  path(s, "trust.state", file);
  if (vd_size(file) >= 0 && vd_remove(file) < 0)
    return -1;
  if (!trusted)
    return vd_sync_dir(s->storage.base);
  token_digest(s->token, digest);
  if (!*digest || save_new(file, digest, 64) < 0)
    return -1;
  return vd_sync_dir(s->storage.base);
}
/* Called with s->lock held. */
static void set_trust_locked(Server *s, bool trusted) {
  if (trusted) session_authorize(&s->session);
  else session_revoke(&s->session);
  s->view.session_active = trusted;
}
int server_refresh_pair(Server *s) {
  pthread_mutex_lock(&s->lock);
  int r = s->active_socket < 0 ? refresh_locked(s) : -1;
  pthread_mutex_unlock(&s->lock);
  return r;
}
bool server_idle(Server *s) {
  pthread_mutex_lock(&s->lock);
  bool idle = s->active_socket < 0;
  pthread_mutex_unlock(&s->lock);
  return idle;
}
bool server_listener_lost(Server *s) {
  pthread_mutex_lock(&s->lock);
  bool lost = s->listener_lost;
  pthread_mutex_unlock(&s->lock);
  return lost;
}
static void hash_progress(void *context, uint64_t done, uint64_t total, bool finished) {
  Server *s = context;
  pthread_mutex_lock(&s->lock);
  s->view.verifying = !finished;
  s->view.verify_done = done;
  s->view.verify_total = total;
  pthread_mutex_unlock(&s->lock);
}
Server *server_create(const ServerOptions *o, StartupDiagnostic *diagnostic) {
  const char *base = o->base, *bind_ip = o->bind_ip, *display_ip = o->display_ip;
  uint16_t port = o->port;
  bool auto_confirm = o->auto_confirm;
  uint64_t test_pair_lifetime_ms = o->test_pair_lifetime_ms;
  const char *stage = "Memoria";
  int result = -1;
  vd_error_reset();
  Server *s = calloc(1, sizeof *s);
  if (!s) {
    if (diagnostic)
      *diagnostic = (StartupDiagnostic){stage, "calloc", -1, 0};
    return NULL;
  }
  s->listener = -1;
  s->active_socket = -1;
  s->port = port;
  s->auto_confirm = auto_confirm;
  s->pair_lifetime_ms = auto_confirm && test_pair_lifetime_ms
                            ? test_pair_lifetime_ms
                            : PAIR_LIFETIME_MS;
  pthread_mutex_init(&s->lock, NULL);
  pthread_mutex_init(&s->operations, NULL);
  stage = "Armazenamento ux0";
  if ((result = storage_init(&s->storage, base)) < 0)
    goto fail_early;
  stage = "Inicializacao rede";
  if ((result = vd_network_init()) < 0)
    goto fail_early;
  vd_error_reset();
  if ((result = setup_tls(s, &stage)) < 0)
    goto fail;
  stage = "Credencial pareamento";
  vd_error_reset();
  if ((result = token_journal(s, NULL)) < 0)
    goto fail;
  s->view.paired = valid_hex(s->token, 64);
  if (trust_load(s))
    set_trust_locked(s, true);
  memcpy(s->view.fingerprint, s->fingerprint, sizeof s->fingerprint);
  snprintf(s->view.ip, sizeof s->view.ip, "%s", display_ip);
  s->view.phase = VD_READY;
  snprintf(s->view.message, sizeof s->view.message, "Pronto para receber");
  stage = "Servidor HTTPS";
  vd_error_reset();
  // Use the current Vita Wi-Fi address for the explicit-address fallback.
  const char *listen_ip = auto_confirm ? bind_ip : display_ip;
  if ((s->listener = vd_listen(listen_ip, port, &s->port)) < 0) {
    result = s->listener;
    goto fail;
  }
  s->view.port = s->port;
  storage_set_hash_observer(hash_progress, s);
  stage = "Geracao QR";
  if ((result = refresh_locked(s)) < 0)
    goto fail;
  if (diagnostic)
    *diagnostic = (StartupDiagnostic){"Pronto", "-", 0, 0};
  return s;
fail:
  if (diagnostic)
    *diagnostic = (StartupDiagnostic){stage, vd_last_operation(), result,
                                      vd_last_error()};
  server_destroy(s);
  return NULL;
fail_early:
  if (diagnostic)
    *diagnostic = (StartupDiagnostic){stage, vd_last_operation(), result,
                                      vd_last_error()};
  pthread_mutex_destroy(&s->operations);
  pthread_mutex_destroy(&s->lock);
  free(s);
  return NULL;
}

void server_snapshot(Server *s, Snapshot *out) {
  pthread_mutex_lock(&s->lock);
  *out = s->view;
  pthread_mutex_unlock(&s->lock);
}
static void phase(Server *s, Phase p, const char *message, const Transfer *t) {
  pthread_mutex_lock(&s->lock);
  s->view.phase = p;
  snprintf(s->view.message, sizeof s->view.message, "%s", message);
  if (t) {
    snprintf(s->view.filename, sizeof s->view.filename, "%s", t->name);
    snprintf(s->view.transfer_id, sizeof s->view.transfer_id, "%s", t->id);
    s->view.offset = t->offset;
    s->view.size = t->size;
    snprintf(s->view.destination, sizeof s->view.destination, "%s", *t->location ? t->location : *t->destination ? t->destination : "ux0:data/VitaDrop/received/");
  }
  pthread_mutex_unlock(&s->lock);
}
void server_decide(Server *s, bool yes) {
  pthread_mutex_lock(&s->lock);
  bool asking = s->view.phase == VD_PAIR_REQUEST || s->view.phase == VD_FILE_REQUEST ||
                s->view.phase == VD_SESSION_REQUEST || s->view.phase == VD_INSTALL_REQUEST;
  bool early = vd_now_ms() + CONFIRMATION_LIFETIME_MS < s->view.confirmation_expiry_ms + CONFIRMATION_GUARD_MS;
  if (asking && early) {
    /* neither yes nor no */
  } else if (asking && s->decision == 0)
    s->decision = yes ? 1 : -1;
  else if (!yes && s->view.phase != VD_INSTALLING && session_is_authorized(&s->session)) {
    set_trust_locked(s, false);
    // A request that already began may finish its current durable operation.
    pthread_mutex_unlock(&s->lock);
    if (trust_save(s, false) < 0)
      phase(s, VD_ERROR, "Acesso revogado, mas nao foi possivel gravar no cartao", NULL);
    return;
  }
  pthread_mutex_unlock(&s->lock);
}
static int confirmation(Server *s, Phase p, const char *msg,
                         const Transfer *t) {
  if (s->auto_confirm)
    return 1;
  uint64_t until = vd_now_ms() + CONFIRMATION_LIFETIME_MS;
  pthread_mutex_lock(&s->lock);
  s->decision = 0;
  s->view.phase = p;
  s->view.confirmation_expiry_ms = until;
  snprintf(s->view.message, sizeof s->view.message, "%s", msg);
  if (t) {
    snprintf(s->view.filename, sizeof s->view.filename, "%s", t->name);
    snprintf(s->view.transfer_id, sizeof s->view.transfer_id, "%s", t->id);
    s->view.size = t->size;
    s->view.offset = t->offset;
  }
  pthread_mutex_unlock(&s->lock);
  int d = 0;
  while (vd_now_ms() < until) {
    pthread_mutex_lock(&s->lock);
    d = s->stop ? -1 : s->decision;
    pthread_mutex_unlock(&s->lock);
    if (d)
      break;
    vd_sleep_ms(50);
  }
  pthread_mutex_lock(&s->lock);
  s->view.confirmation_expiry_ms = 0;
  pthread_mutex_unlock(&s->lock);
  phase(s, VD_READY, d == 1 ? "Confirmado" : d < 0 ? "Solicitacao recusada" : "Prazo de confirmacao expirado", t);
  return d;
}
static int bio_send(void *obj, const unsigned char *b, size_t n) {
  Connection *c = obj;
  if (vd_now_ms() > c->deadline)
    return MBEDTLS_ERR_SSL_TIMEOUT;
  int k = vd_send(c->socket, b, n);
  return k < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : k;
}
static int bio_recv(void *obj, unsigned char *b, size_t n) {
  Connection *c = obj;
  if (vd_now_ms() > c->deadline)
    return MBEDTLS_ERR_SSL_TIMEOUT;
  int k = vd_recv(c->socket, b, n);
  return k < 0 ? MBEDTLS_ERR_SSL_TIMEOUT : k;
}
static int tls_read(Connection *c, void *b, size_t n) {
  if (vd_now_ms() > c->deadline)
    return -1;
  return mbedtls_ssl_read(&c->ssl, b, n);
}
static bool tls_write(Connection *c, const char *b, size_t n) {
  while (n) {
    int k = mbedtls_ssl_write(&c->ssl, (const unsigned char *)b, n);
    if (k <= 0)
      return false;
    b += k;
    n -= k;
  }
  return true;
}
static const char *reason(int status) {
  switch (status) {
  case 200:
    return "OK";
  case 400:
    return "Bad Request";
  case 403:
    return "Forbidden";
  case 404:
    return "Not Found";
  case 409:
    return "Conflict";
  case 413:
    return "Payload Too Large";
  case 422:
    return "Unprocessable Content";
  case 507:
    return "Insufficient Storage";
  default:
    return "Internal Server Error";
  }
}
static void response(Connection *c, int code, const char *body) {
  char header[180];
  int n = snprintf(
      header, sizeof header,
      "HTTP/1.1 %d %s\r\nContent-Type: application/json\r\nContent-Length: "
      "%u\r\nConnection: close\r\n\r\n",
      code, reason(code), (unsigned)strlen(body));
  c->deadline = vd_now_ms() + 5000;
  if (n > 0 && (size_t)n < sizeof header && tls_write(c, header, n))
    tls_write(c, body, strlen(body));
}
static void result(Connection *c, int code, const Transfer *t) {
  if (code == 200 && t) {
    char b[180];
    snprintf(b, sizeof b, "{\"offset\":%u,\"size\":%u,\"block_max\":%u,\"complete\":%s%s}",
             (unsigned)t->offset, (unsigned)t->size, (unsigned)VD_BLOCK_MAX,
             t->complete ? "true" : "false", t->identical ? ",\"identical\":true" : "");
    response(c, 200, b);
  } else {
    char b[100];
    snprintf(b, sizeof b, "{\"error\":\"%s\"}", reason(code));
    response(c, code, b);
  }
}
static void reject_confirmation(Connection *c, int decision) {
  response(c, 403, decision < 0 ? "{\"error\":\"confirmation_rejected\"}"
                             : "{\"error\":\"confirmation_expired\"}");
}
static bool copy_header(char *dst, size_t cap, const char *value) {
  if (*dst || strlen(value) >= cap || !*value)
    return false;
  strcpy(dst, value);
  return true;
}
static int request(Connection *c, Request *r) {
  char header[HEADER_MAX + 1];
  size_t n = 0;
  while (n < HEADER_MAX) {
    if (tls_read(c, header + n, 1) != 1)
      return -1;
    if (header[n] == 0)
      return 400;
    n++;
    if (n >= 4 && !memcmp(header + n - 4, "\r\n\r\n", 4))
      break;
  }
  if (n == HEADER_MAX && memcmp(header + n - 4, "\r\n\r\n", 4))
    return 400;
  header[n] = 0;
  memset(r, 0, sizeof *r);
  char *save = NULL, *line = strtok_r(header, "\r\n", &save);
  char version[16], extra;
  if (!line ||
      sscanf(line, "%7s %95s %15s %c", r->method, r->path, version, &extra) !=
          3 ||
      strcmp(version, "HTTP/1.1"))
    return 400;
  while ((line = strtok_r(NULL, "\r\n", &save))) {
    char *sep = strchr(line, ':');
    if (!sep)
      return 400;
    *sep = 0;
    char *value = sep + 1;
    while (*value == ' ' || *value == '\t')
      value++;
    size_t len = strlen(value);
    while (len && (value[len - 1] == ' ' || value[len - 1] == '\t'))
      value[--len] = 0;
    if (!strcasecmp(line, "Authorization")) {
      if (!copy_header(r->auth, sizeof r->auth, value))
        return 400;
    } else if (!strcasecmp(line, "Content-Length")) {
      if (r->has_length || !parse_u64(value, &r->length))
        return 400;
      r->has_length = true;
    } else if (!strcasecmp(line, "Transfer-Encoding"))
      return 400;
    else if (!strcasecmp(line, "X-File-Name")) {
      if (!copy_header(r->name, sizeof r->name, value))
        return 400;
    } else if (!strcasecmp(line, "X-File-Size")) {
      if (!copy_header(r->size, sizeof r->size, value))
        return 400;
    } else if (!strcasecmp(line, "X-Replace-SHA256")) {
      if (!copy_header(r->replace_hash, sizeof r->replace_hash, value)) return 400;
    } else if (!strcasecmp(line, "X-File-SHA256")) {
      if (!copy_header(r->hash, sizeof r->hash, value))
        return 400;
    } else if (!strcasecmp(line, "X-Target-Path")) {
      if (!copy_header(r->target_path, sizeof r->target_path, value)) return 400;
    } else if (!strcasecmp(line, "X-Operation")) {
      if (!copy_header(r->operation, sizeof r->operation, value)) return 400;
    } else if (!strcasecmp(line, "X-Operation-ID")) {
      if (!copy_header(r->operation_id, sizeof r->operation_id, value)) return 400;
    } else if (!strcasecmp(line, "X-Remote-Path")) {
      if (!copy_header(r->remote_path, sizeof r->remote_path, value)) return 400;
    } else if (!strcasecmp(line, "X-Offset")) {
      if (!copy_header(r->offset, sizeof r->offset, value))
        return 400;
    }
  }
  if (r->length > VD_BLOCK_MAX)
    return 413;
  return 200;
}
static void handle_pair(Server *s, Connection *c, Request *r) {
  if (strcmp(r->method, "POST") || r->length) {
    result(c, 400, NULL);
    return;
  }
  pthread_mutex_lock(&s->lock);
  bool valid = vd_now_ms() < s->view.pair_expiry_ms &&
               !strncmp(r->auth, "Pair ", 5) &&
               equal_secret(r->auth + 5, s->secret);
  if (valid) {
    s->secret[0] = 0;
    s->view.qr[0] = 0;
    s->view.pair_expiry_ms = 0;
  }
  pthread_mutex_unlock(&s->lock);
  if (!valid) {
    response(c, 403, "{\"error\":\"pairing_code_invalid\"}");
    return;
  }
  int decision = confirmation(s, VD_PAIR_REQUEST,
                              "Aceitar pareamento do iPhone?", NULL);
  if (decision != 1) {
    reject_confirmation(c, decision);
    return;
  }
  char token[65];
  if (random_hex(token) < 0 || token_journal(s, token) < 0) {
    result(c, 500, NULL);
    return;
  }
  // The X just pressed is the trust: the new iPhone starts with access.
  pthread_mutex_lock(&s->lock);
  strcpy(s->token, token);
  s->view.paired = true;
  set_trust_locked(s, true);
  pthread_mutex_unlock(&s->lock);
  if (trust_save(s, true) < 0) {
    pthread_mutex_lock(&s->lock);
    set_trust_locked(s, false);
    pthread_mutex_unlock(&s->lock);
  }
  char body[90];
  snprintf(body, sizeof body, "{\"token\":\"%s\"}", token);
  response(c, 200, body);
  phase(s, VD_READY, "iPhone pareado", NULL);
}
static bool authenticated(Server *s, Request *r) {
  pthread_mutex_lock(&s->lock);
  bool yes =
      !strncmp(r->auth, "Bearer ", 7) && equal_secret(r->auth + 7, s->token);
  pthread_mutex_unlock(&s->lock);
  return yes;
}
static bool session_active(Server *s) {
  pthread_mutex_lock(&s->lock);
  bool active = session_is_authorized(&s->session);
  pthread_mutex_unlock(&s->lock);
  return active;
}
static void handle_session(Server *s, Connection *c, Request *r) {
  if (r->length) {
    result(c, 400, NULL);
    return;
  }
  if (!strcmp(r->method, "GET")) {
    response(c, 200, session_active(s) ? "{\"active\":true}" : "{\"active\":false}");
    return;
  }
  if (!strcmp(r->method, "POST")) {
    if (!session_active(s)) {
      int decision = confirmation(s, VD_SESSION_REQUEST,
                                  "Autorizar acesso do iPhone?", NULL);
      if (decision != 1) {
        reject_confirmation(c, decision);
        return;
      }
      pthread_mutex_lock(&s->lock);
      set_trust_locked(s, true);
      pthread_mutex_unlock(&s->lock);
      if (trust_save(s, true) < 0) {
        result(c, 500, NULL);
        return;
      }
    }
    response(c, 200, "{\"active\":true}");
    return;
  }
  if (!strcmp(r->method, "DELETE")) {
    pthread_mutex_lock(&s->lock);
    set_trust_locked(s, false);
    pthread_mutex_unlock(&s->lock);
    if (trust_save(s, false) < 0) {
      result(c, 500, NULL);
      return;
    }
    response(c, 200, "{\"active\":false}");
    return;
  }
  result(c, 400, NULL);
}
/* The background core lives inside SceShell's memory and uses smaller buffers. */
#ifndef VD_PIPE_CHUNK
#define VD_PIPE_CHUNK (1024u * 1024u)
#endif
/* Two buffers handed between the network thread and a writer thread. */
typedef struct {
  StorageBlock *block;
  unsigned char *buffer[2];
  size_t length[2];
  bool full[2], done, failed, threaded;
  pthread_mutex_t lock;
  pthread_cond_t changed;
  pthread_t thread;
} Pipe;
static void *pipe_writer(void *arg) {
  Pipe *p = arg;
  for (int i = 0;; i ^= 1) {
    pthread_mutex_lock(&p->lock);
    while (!p->full[i] && !p->done) pthread_cond_wait(&p->changed, &p->lock);
    if (!p->full[i]) {
      pthread_mutex_unlock(&p->lock);
      return NULL;
    }
    bool skip = p->failed;
    pthread_mutex_unlock(&p->lock);
    bool ok = skip || storage_write_block(p->block, p->buffer[i], p->length[i]) == 0;
    pthread_mutex_lock(&p->lock);
    if (!ok) p->failed = true;
    p->full[i] = false;
    pthread_cond_broadcast(&p->changed);
    pthread_mutex_unlock(&p->lock);
  }
}
static void pipe_start(Pipe *p, StorageBlock *block) {
  p->block = block;
  p->full[0] = p->full[1] = p->done = p->failed = false;
  p->threaded = false;
  static bool ready;
  if (!ready) {
    ready = !pthread_mutex_init(&p->lock, NULL) && !pthread_cond_init(&p->changed, NULL);
    if (!ready) return;
  }
  p->threaded = pthread_create(&p->thread, NULL, pipe_writer, p) == 0;
}
static unsigned char *pipe_claim(Pipe *p, int slot) {
  if (!p->threaded) return p->failed ? NULL : p->buffer[slot];
  pthread_mutex_lock(&p->lock);
  while (p->full[slot] && !p->failed) pthread_cond_wait(&p->changed, &p->lock);
  bool failed = p->failed;
  pthread_mutex_unlock(&p->lock);
  return failed ? NULL : p->buffer[slot];
}
static void pipe_submit(Pipe *p, int slot, size_t length) {
  if (!p->threaded) {
    if (storage_write_block(p->block, p->buffer[slot], length) < 0) p->failed = true;
    return;
  }
  pthread_mutex_lock(&p->lock);
  p->length[slot] = length;
  p->full[slot] = true;
  pthread_cond_broadcast(&p->changed);
  pthread_mutex_unlock(&p->lock);
}
/* Waits for pending writes; returns true when any write failed. */
static bool pipe_finish(Pipe *p) {
  if (p->threaded) {
    pthread_mutex_lock(&p->lock);
    p->done = true;
    pthread_cond_broadcast(&p->changed);
    pthread_mutex_unlock(&p->lock);
    pthread_join(p->thread, NULL);
  }
  return p->failed;
}
static void handle_block(Server *s, Connection *c, Request *r, Transfer *t) {
  uint64_t offset;
  if (!r->has_length || !parse_u64(r->offset, &offset)) {
    result(c, 400, NULL);
    return;
  }
  StorageBlock block;
  int code =
      storage_begin_block(&s->storage, t, offset, (size_t)r->length, &block);
  if (code != 200) {
    result(c, code, NULL);
    return;
  }
  phase(s, VD_RECEIVING, "Recebendo arquivo", t);
  // Allow at least 256 KiB/s on top of the usual two minutes.
  c->deadline = vd_now_ms() + 120000 + r->length / 256;
  uint64_t remaining = r->length;
  // One thread decrypts TLS while another writes the card and hashes, each on
  // its own megabyte buffer. TLS hands over at most 16 KiB per record, and the
  // card is far faster with megabyte writes.
  static Pipe pipe;
  pipe.buffer[0] = malloc(2 * VD_PIPE_CHUNK);
  if (!pipe.buffer[0]) {
    storage_abort_block(&block);
    result(c, 500, NULL);
    return;
  }
  pipe.buffer[1] = pipe.buffer[0] + VD_PIPE_CHUNK;
  pipe_start(&pipe, &block);
  int slot = 0;
  bool lost = false;
  while (remaining && !lost) {
    unsigned char *buffer = pipe_claim(&pipe, slot);
    if (!buffer) break;
    size_t held = 0, want = remaining < VD_PIPE_CHUNK ? (size_t)remaining : VD_PIPE_CHUNK;
    while (held < want) {
      int k = tls_read(c, buffer + held, want - held);
      if (k <= 0) {
        lost = true;
        break;
      }
      held += (size_t)k;
    }
    if (lost) break;
    remaining -= held;
    pipe_submit(&pipe, slot, held);
    slot ^= 1;
  }
  bool failed = pipe_finish(&pipe);
  free(pipe.buffer[0]);
  if (lost) {
    storage_abort_block(&block);
    phase(s, VD_ERROR, "Envio interrompido. Pode retomar.", t);
    return;
  }
  if (failed || remaining) {
    storage_abort_block(&block);
    phase(s, VD_ERROR, "Falha ao gravar arquivo", t);
    uint64_t available;
    result(c, vd_free_space(s->storage.base, &available) == 0 && available < 1048576 ? 507 : 500, NULL);
    return;
  }
  code = storage_commit_block(&s->storage, t, &block, (size_t)r->length);
  phase(s, code == 200 ? VD_RECEIVING : VD_ERROR,
        code == 200 ? "Recebendo arquivo" : "Falha ao salvar progresso", t);
  result(c, code, t);
}
/* GET lists, POST trashes X-Remote-Path under X-Operation-ID, DELETE empties;
 * POST and DELETE on /v2/trash/<id> restore and remove one item. */
static void handle_trash(Server *s, Connection *c, Request *r) {
  const char *id = r->path + strlen("/v2/trash");
  uint64_t now = (uint64_t)time(NULL), skip = 0;
  int code = 400;
  c->deadline = vd_now_ms() + 120000;
  if (r->length || (*id && (*id != '/' || !valid_hex(id + 1, 32)))) {
    result(c, 400, NULL);
    return;
  }
  if (*id) {
    if (!strcmp(r->method, "POST")) code = trash_restore(&s->storage, id + 1);
    else if (!strcmp(r->method, "DELETE")) code = trash_remove(&s->storage, id + 1);
  } else if (!strcmp(r->method, "GET")) {
    char body[8192];
    if (!*r->offset || (parse_u64(r->offset, &skip) && skip < 1000000)) {
      if (!skip) trash_purge(&s->storage, now);
      code = trash_list(&s->storage, (unsigned)skip, now, body, sizeof body);
    }
    if (code == 200) {
      response(c, 200, body);
      return;
    }
  } else if (!strcmp(r->method, "DELETE")) code = trash_empty(&s->storage);
  else if (!strcmp(r->method, "POST")) {
    char remote[VD_PATH_MAX];
    int n = hex_decode(r->remote_path, (unsigned char *)remote, sizeof remote - 1);
    if (n > 0 && !memchr(remote, 0, n)) {
      remote[n] = 0;
      code = trash_put(&s->storage, r->operation_id, remote, now);
    }
  }
  if (code == 200) response(c, 200, "{\"complete\":true}");
  else result(c, code, NULL);
}
static void install_progress(void *context, uint64_t done, uint64_t total) {
  Server *s = context;
  pthread_mutex_lock(&s->lock);
  s->view.install_done = done;
  s->view.install_total = total;
  pthread_mutex_unlock(&s->lock);
}
static void install_failed(Server *s, Connection *c, VpkResult why, int system) {
  static const struct { VpkResult result; const char *code, *message; } known[] = {
      {VPK_DAMAGED, "vpk_damaged", "O VPK esta danificado. Nada foi instalado."},
      {VPK_UNSUPPORTED, "vpk_unsupported", "Este tipo de VPK nao e aceito. Nada foi instalado."},
      {VPK_UNSAFE_NAME, "vpk_unsafe", "O VPK tenta gravar fora da pasta dele. Nada foi instalado."},
      {VPK_NOT_AN_APP, "vpk_not_app", "O arquivo nao e um app do Vita. Nada foi instalado."},
      {VPK_PROTECTED, "vpk_protected", "O VPK usa o codigo de um jogo ou do sistema. Nada foi instalado."},
      {VPK_NO_SPACE, "vpk_space", "Falta espaco no cartao. Nada foi instalado."},
      {VPK_REFUSED, "vpk_refused", "O Vita recusou a instalacao."}};
  const char *code = "vpk_failed", *message = "Falha ao ler ou gravar no cartao. Nada foi instalado.";
  for (unsigned i = 0; i < sizeof known / sizeof *known; i++)
    if (known[i].result == why) {
      code = known[i].code;
      message = known[i].message;
    }
  phase(s, VD_READY, message, NULL);
  char body[96];
  snprintf(body, sizeof body, "{\"error\":\"%s\",\"code\":\"%08X\"}", code, (unsigned)system);
  response(c, 422, body);
}
/* Only with X on the console, every time: an app can do anything the console
 * lets it, and trusting an iPhone with files is not trusting every VPK. */
static void handle_install(Server *s, Connection *c, Request *r) {
  char remote[VD_PATH_MAX], file[VD_PATH_MAX], hash[65];
  int n = hex_decode(r->remote_path, (unsigned char *)remote, sizeof remote - 1);
  if (strcmp(r->method, "POST") || r->length || n <= 4 || memchr(remote, 0, n) || !valid_hex(r->hash, 64)) {
    result(c, 400, NULL);
    return;
  }
  remote[n] = 0;
  if (strcasecmp(remote + n - 4, ".vpk")) {
    result(c, 400, NULL);
    return;
  }
  int code = explorer_resolve(&s->storage, remote, false, file);
  if (code == 200 && vd_file_type(file) != 2)
    code = 404;
  uint64_t size;
  if (code == 200)
    code = explorer_info(&s->storage, remote, &size, hash);
  if (code == 200 && strcmp(hash, r->hash))
    code = 409;
  if (code != 200) {
    result(c, code, NULL);
    return;
  }
  VpkInfo info;
  VpkResult why = vpk_inspect(file, &info);
  if (why != VPK_OK) {
    install_failed(s, c, why, 0);
    return;
  }
  bool replaces = installer_present(&s->storage, info.title_id);
  pthread_mutex_lock(&s->lock);
  snprintf(s->view.app_title, sizeof s->view.app_title, "%s", info.title);
  snprintf(s->view.app_id, sizeof s->view.app_id, "%s", info.title_id);
  s->view.app_replaces = replaces;
  s->view.app_full_access = info.full_access;
  s->view.install_done = 0;
  s->view.install_total = info.bytes;
  pthread_mutex_unlock(&s->lock);
  int decision = confirmation(s, VD_INSTALL_REQUEST, "Instalar este app?", NULL);
  if (decision != 1) {
    reject_confirmation(c, decision);
    return;
  }
  phase(s, VD_INSTALLING, "Instalando", NULL);
  int system;
  why = installer_run(&s->storage, file, &info, install_progress, s, &system);
  if (why != VPK_OK) {
    install_failed(s, c, why, system);
    return;
  }
  char body[256];
  snprintf(body, sizeof body, "Instalado: %.120s", info.title);
  phase(s, VD_READY, body, NULL);
  snprintf(body, sizeof body, "{\"title\":\"%s\",\"title_id\":\"%s\",\"replaced\":%s}", info.title,
           info.title_id, replaces ? "true" : "false");
  response(c, 200, body);
}
static void handle(Server *s, Connection *c, Request *r) {
  if (!strcmp(r->path, "/v1/pair")) {
    handle_pair(s, c, r);
    return;
  }
  if (!authenticated(s, r)) {
    response(c, 403, "{\"error\":\"pairing_required\"}");
    return;
  }
  if (!strcmp(r->path, "/v2/session")) {
    handle_session(s, c, r);
    return;
  }
  bool v2 = !strncmp(r->path, "/v2/", 4);
  if (v2 && !session_active(s)) {
    response(c, 403, "{\"error\":\"session_required\"}");
    return;
  }
  if (!strcmp(r->path, "/v2/install")) {
    handle_install(s, c, r);
    return;
  }
  if (!strcmp(r->path, "/v2/trash") || !strncmp(r->path, "/v2/trash/", 10)) {
    handle_trash(s, c, r);
    return;
  }
  if (!strcmp(r->path, "/v2/directories")) {
    char remote[VD_PATH_MAX];
    int n = hex_decode(r->remote_path, (unsigned char *)remote, sizeof remote - 1);
    if (r->length || n <= 0 || memchr(remote, 0, n)) {
      result(c, 400, NULL); return;
    }
    remote[n] = 0;
    if (!strcmp(r->method, "GET")) {
      uint64_t skip = 0;
      if (*r->offset && (!parse_u64(r->offset, &skip) || skip > 1000000)) {
        result(c, 400, NULL); return;
      }
      char body[8192];
      int code = explorer_list(&s->storage, remote, (unsigned)skip, body, sizeof body);
      if (code == 200) response(c, 200, body);
      else result(c, code, NULL);
    } else if (!strcmp(r->method, "POST")) {
      int code = explorer_mkdir(&s->storage, remote);
      if (code == 200) response(c, 200, "{\"created\":true}");
      else result(c, code, NULL);
    } else if (!strcmp(r->method, "DELETE")) {
      int code = explorer_rmdir(&s->storage, remote);
      if (code == 200) response(c, 200, "{\"deleted\":true}");
      else result(c, code, NULL);
    } else result(c, 400, NULL);
    return;
  }
  if (!strcmp(r->path, "/v2/file") || !strcmp(r->path, "/v2/read") ||
      !strcmp(r->path, "/v2/mutations")) {
    char remote[VD_PATH_MAX];
    int n = hex_decode(r->remote_path, (unsigned char *)remote, sizeof remote - 1);
    if (r->length || n <= 0 || memchr(remote, 0, n)) { result(c, 400, NULL); return; }
    remote[n] = 0;
    if (!strcmp(r->path, "/v2/file") && !strcmp(r->method, "GET")) {
      uint64_t size;
      char hash[65], body[160];
      c->deadline = vd_now_ms() + 120000;
      int code = explorer_info(&s->storage, remote, &size, hash);
      if (code != 200) { result(c, code, NULL); return; }
      if (size > VD_MAX_FILE) { result(c, 413, NULL); return; }
      snprintf(body, sizeof body, "{\"size\":%u,\"sha256\":\"%s\"}", (unsigned)size, hash);
      response(c, 200, body);
    } else if (!strcmp(r->path, "/v2/read") && !strcmp(r->method, "GET")) {
      uint64_t offset;
      if (!parse_u64(r->offset, &offset) || offset > VD_MAX_FILE) { result(c, 400, NULL); return; }
      unsigned char *bytes = malloc(VD_READ_CHUNK);
      if (!bytes) { result(c, 500, NULL); return; }
      int count = explorer_read(&s->storage, remote, offset, bytes, VD_READ_CHUNK);
      if (count < 0) { free(bytes); result(c, 404, NULL); return; }
      char header[200];
      int written = snprintf(header, sizeof header,
        "HTTP/1.1 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %u\r\nConnection: close\r\n\r\n", (unsigned)count);
      if (written > 0 && (size_t)written < sizeof header && tls_write(c, header, written))
        tls_write(c, (char *)bytes, count);
      free(bytes);
    } else if (!strcmp(r->path, "/v2/mutations") && !strcmp(r->method, "POST")) {
      char target[VD_PATH_MAX] = {0};
      if (*r->target_path) {
        int len = hex_decode(r->target_path, (unsigned char *)target, sizeof target - 1);
        if (len <= 0 || memchr(target, 0, len)) { result(c, 400, NULL); return; }
      }
      int code = explorer_mutate(&s->storage, r->operation, r->operation_id, remote, target, r->hash);
      if (code == 200) response(c, 200, "{\"complete\":true}");
      else result(c, code, NULL);
    } else result(c, 400, NULL);
    return;
  }
  const char *prefix = v2 ? "/v2/transfers/" : "/v1/transfers/";
  if (strncmp(r->path, prefix, strlen(prefix))) {
    result(c, 404, NULL);
    return;
  }
  const char *rest = r->path + strlen(prefix);
  if (strlen(rest) < 32) {
    result(c, 400, NULL);
    return;
  }
  char id[33];
  memcpy(id, rest, 32);
  id[32] = 0;
  const char *suffix = rest + 32;
  if (!valid_hex(id, 32)) {
    result(c, 400, NULL);
    return;
  }
  if (v2 && !strcmp(suffix, "/location") && !strcmp(r->method, "POST")) {
    char remote[VD_PATH_MAX];
    int len = hex_decode(r->remote_path, (unsigned char *)remote, sizeof remote - 1);
    if (r->length || len <= 0 || memchr(remote, 0, len)) { result(c, 400, NULL); return; }
    remote[len] = 0;
    int code = storage_relocate(&s->storage, id, remote);
    if (code == 200) response(c, 200, "{\"updated\":true}");
    else result(c, code, NULL);
    return;
  }
  if (strcmp(suffix, "") && strcmp(suffix, "/data") &&
      strcmp(suffix, "/finish")) {
    result(c, 404, NULL);
    return;
  }
  if (!*suffix && !strcmp(r->method, "DELETE")) {
    if (r->length) {
      result(c, 400, NULL);
      return;
    }
    int code = storage_delete(&s->storage, id);
    if (code == 200) {
      phase(s, VD_READY, "Transferencia descartada", NULL);
      response(c, 200, "{\"deleted\":true}");
    } else
      result(c, code, NULL);
    return;
  }
  Transfer t;
  int code = storage_get(&s->storage, id, &t);
  if (!*suffix && !strcmp(r->method, "PUT")) {
    Transfer in = {0};
    strcpy(in.id, id);
    int n = hex_decode(r->name, (unsigned char *)in.name, VD_NAME_MAX);
    if (r->length || n <= 0 || memchr(in.name, 0, n) ||
        !parse_u64(r->size, &in.size) || in.size > VD_MAX_FILE ||
        !valid_hex(r->hash, 64)) {
      result(c, 400, NULL);
      return;
    }
    in.name[n] = 0;
    if (!valid_name(in.name)) {
      result(c, 400, NULL);
      return;
    }
    strcpy(in.hash, r->hash);
    if (*r->remote_path) {
      int len = hex_decode(r->remote_path, (unsigned char *)in.destination, sizeof in.destination - 1);
      char folder[VD_PATH_MAX];
      if (!v2 || in.name[0] == '.' || len <= 0 || memchr(in.destination, 0, len) ||
          explorer_resolve(&s->storage, in.destination, true, folder) != 200 ||
          vd_file_type(folder) != 1) { result(c, 403, NULL); return; }
    }
    if (*r->replace_hash) {
      if (!v2 || !*in.destination || !valid_hex(r->replace_hash, 64)) { result(c, 400, NULL); return; }
      strcpy(in.replace_hash, r->replace_hash);
    }
    if (code == 404 && !v2) {
      int decision = confirmation(s, VD_FILE_REQUEST, "Aceitar arquivo?", &in);
      if (decision != 1) {
        reject_confirmation(c, decision);
        return;
      }
    }
    // Resuming a large delivery may first re-verify it; show which file is being checked.
    phase(s, VD_RECEIVING, "Conferindo arquivo no Vita", &in);
    vd_error_reset();
    code = storage_create(&s->storage, &in, &t);
    if (code == 200)
      phase(s, t.complete ? VD_DONE : VD_RECEIVING,
            t.complete ? "Arquivo recebido" : "Transferencia pronta", &t);
    else {
      char message[160];
      if (code == 500 && vd_last_error() < 0)
        snprintf(message, sizeof message, "%s: %08X", vd_last_operation(), (unsigned)vd_last_error());
      else
        snprintf(message, sizeof message, "%s", code == 507 ? "Espaco insuficiente" : "Falha ao preparar arquivo");
      phase(s, VD_ERROR, message, &in);
    }
    result(c, code, &t);
    return;
  }
  if (code != 200) {
    result(c, code, NULL);
    return;
  }
  if (!strcmp(suffix, "/data") && !strcmp(r->method, "PUT")) {
    handle_block(s, c, r, &t);
    return;
  }
  if (r->length) {
    result(c, 400, NULL);
    return;
  }
  if (!*suffix && !strcmp(r->method, "GET")) {
    result(c, 200, &t);
    return;
  }
  if (!strcmp(suffix, "/finish") && !strcmp(r->method, "POST")) {
    phase(s, VD_RECEIVING, "Verificando integridade...", &t);
    code = storage_finish(&s->storage, &t);
    phase(s, code == 200 ? VD_DONE : VD_ERROR,
          code == 200 ? "Arquivo recebido" : "Falha na verificacao", &t);
    result(c, code, &t);
    return;
  }
  result(c, 400, NULL);
}
int server_move_last(Server *s, const char *id, const char *directory) {
  if (pthread_mutex_trylock(&s->operations)) {
    phase(s, VD_ERROR, "Aguarde a operacao atual do iPhone", NULL);
    return 409;
  }
  Transfer t;
  int code = storage_get(&s->storage, id, &t);
  if (code == 200 && t.complete) {
    char source[VD_PATH_MAX], target[VD_PATH_MAX], operation_id[65];
    int length;
    if (*t.location) length = snprintf(source, sizeof source, "%s", t.location);
    else if (*t.destination) length = snprintf(source, sizeof source, "%s/%s", t.destination, t.name);
    else length = snprintf(source, sizeof source, "ux0:/data/VitaDrop/received/%s-%s", t.id, t.name);
    int target_length = snprintf(target, sizeof target, "%s/%s", directory, t.name);
    if (length < 0 || length >= VD_PATH_MAX || target_length < 0 || target_length >= VD_PATH_MAX ||
        random_hex(operation_id) < 0) code = 400;
    else {
      operation_id[32] = 0;
      code = explorer_mutate(&s->storage, "move", operation_id, source, target, t.hash);
      if (code == 200) code = storage_relocate(&s->storage, id, target);
      if (code == 200) {
        strcpy(t.location, target);
        phase(s, VD_DONE, "Arquivo movido", &t);
      }
    }
  } else if (code == 200) code = 409;
  if (code != 200) phase(s, VD_ERROR, code == 409 ? "Destino ocupado ou arquivo alterado" : "Falha ao mover arquivo", NULL);
  pthread_mutex_unlock(&s->operations);
  return code;
}
void server_run(Server *s) {
  unsigned failures = 0;
  // On the server's own thread: expired folders can take a while.
  pthread_mutex_lock(&s->operations);
  trash_purge(&s->storage, (uint64_t)time(NULL));
  installer_clean(&s->storage);
  pthread_mutex_unlock(&s->operations);
  for (;;) {
    pthread_mutex_lock(&s->lock);
    bool stopping = s->stop;
    int listener = s->listener;
    pthread_mutex_unlock(&s->lock);
    if (stopping)
      break;
    int fd = vd_accept(listener);
    if (fd < 0) {
      if (++failures == 50) {
        pthread_mutex_lock(&s->lock);
        s->listener_lost = true;
        pthread_mutex_unlock(&s->lock);
      }
      vd_sleep_ms(failures < 50 ? 20 : 500);
      continue;
    }
    failures = 0;
    pthread_mutex_lock(&s->lock);
    if (s->stop) {
      pthread_mutex_unlock(&s->lock);
      vd_socket_close(fd);
      break;
    }
    s->active_socket = fd;
    pthread_mutex_unlock(&s->lock);
    Connection c = {.socket = fd, .deadline = vd_now_ms() + 30000};
    mbedtls_ssl_init(&c.ssl);
    if (!mbedtls_ssl_setup(&c.ssl, &s->config)) {
      mbedtls_ssl_set_bio(&c.ssl, &c, bio_send, bio_recv, NULL);
      if (!mbedtls_ssl_handshake(&c.ssl)) {
        Request req;
        int code = request(&c, &req);
        if (code == 200) {
          pthread_mutex_lock(&s->operations);
          handle(s, &c, &req);
          pthread_mutex_unlock(&s->operations);
        }
        else if (code > 0)
          result(&c, code, NULL);
        (void)mbedtls_ssl_close_notify(&c.ssl);
      }
    }
    mbedtls_ssl_free(&c.ssl);
    pthread_mutex_lock(&s->lock);
    if (s->active_socket == fd) {
      s->active_socket = -1;
      vd_socket_close(fd);
    }
    pthread_mutex_unlock(&s->lock);
  }
}
void server_stop(Server *s) {
  pthread_mutex_lock(&s->lock);
  s->stop = true;
  int a = s->active_socket, l = s->listener;
  s->active_socket = -1;
  s->listener = -1;
  vd_socket_close(a);
  vd_socket_close(l);
  pthread_mutex_unlock(&s->lock);
}
void server_destroy(Server *s) {
  if (!s)
    return;
  server_stop(s);
  storage_set_hash_observer(NULL, NULL);
  mbedtls_ssl_config_free(&s->config);
  mbedtls_x509_crt_free(&s->cert);
  mbedtls_pk_free(&s->key);
  mbedtls_ctr_drbg_free(&s->drbg);
  mbedtls_entropy_free(&s->entropy);
  pthread_mutex_destroy(&s->operations);
  pthread_mutex_destroy(&s->lock);
  free(s);
}
