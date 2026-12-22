#include "qrcodegen.h"
#include "server.h"
#include "domain/remote_path.h"
#include "infrastructure/core_link.h"
#include "infrastructure/mdns.h"
#include <psp2/io/stat.h>
#include <stdatomic.h>
#include <inttypes.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <vita2d.h>

/* Palette: iOS-like dark glass over the scenery, system green/orange accents. */
#define BG RGBA8(8, 14, 26, 255)
#define CARD RGBA8(14, 20, 34, 200)
#define GLASS_HI RGBA8(255, 255, 255, 34)
#define LINE RGBA8(255, 255, 255, 24)
#define TEXT RGBA8(246, 248, 255, 255)
#define MUTED RGBA8(172, 182, 198, 255)
#define AQUA RGBA8(77, 238, 220, 255)
#define GREEN RGBA8(48, 209, 88, 255)
#define TRACK RGBA8(255, 255, 255, 40)
#define WARN RGBA8(255, 159, 10, 255)
#define INK RGBA8(4, 22, 28, 255)
#define DARK RGBA8(5, 12, 22, 255)
#define WHITE RGBA8(255, 255, 255, 255)

static vita2d_pgf *font;

/* ---------- drawing primitives ---------- */

static void rounded(float x, float y, float w, float h, float r, unsigned c) {
  if (w <= 0 || h <= 0) return;
  if (r * 2 > h) r = h / 2;
  if (r * 2 > w) r = w / 2;
  /* Non-overlapping spans, so translucent fills stay uniform at the corners. */
  if (h - 2 * r > 0) vita2d_draw_rectangle(x, y + r, w, h - 2 * r, c);
  for (int i = 0; i < (int)r; i++) {
    float dy = r - i - 0.5f, dx = r - __builtin_sqrtf(r * r - dy * dy);
    vita2d_draw_rectangle(x + dx, y + i, w - 2 * dx, 1, c);
    vita2d_draw_rectangle(x + dx, y + h - 1 - i, w - 2 * dx, 1, c);
  }
}
static void thick_line(float x0, float y0, float x1, float y1, float t,
                       unsigned c) {
  for (float d = -t / 2; d <= t / 2; d += 0.5f) {
    vita2d_draw_line(x0 + d, y0, x1 + d, y1, c);
    vita2d_draw_line(x0, y0 + d, x1, y1 + d, c);
  }
}
static void text(int x, int y, unsigned color, float scale, const char *s) {
  if (font) vita2d_pgf_draw_text(font, x, y, color, scale, s);
}
/* PGF has no bold face: a 1px double pass gives the mockup's heavy titles. */
static void bold(int x, int y, unsigned color, float scale, const char *s) {
  text(x, y, color, scale, s);
  text(x + 1, y, color, scale, s);
}
static int width(float scale, const char *s) {
  return font ? vita2d_pgf_text_width(font, scale, s) : 0;
}
static void text_right(int right, int y, unsigned color, float scale,
                       const char *s) {
  text(right - width(scale, s), y, color, scale, s);
}
static void fit(char *out, size_t cap, const char *s, float scale, int max) {
  snprintf(out, cap, "%s", s);
  size_t n = strlen(out);
  if (width(scale, out) <= max) return;
  while (n > 4) {
    n--;
    /* Never cut a UTF-8 sequence in half. */
    while (n > 0 && ((unsigned char)out[n] & 0xc0) == 0x80) n--;
    out[n] = 0;
    char probe[300];
    snprintf(probe, sizeof probe, "%s...", out);
    if (width(scale, probe) <= max) {
      snprintf(out, cap, "%s", probe);
      return;
    }
  }
}
static void size_text(uint64_t bytes, char *out, size_t cap) {
  double v = (double)bytes;
  const char *unit = "B";
  if (v >= 1e9) { v /= 1e9; unit = "GB"; }
  else if (v >= 1e6) { v /= 1e6; unit = "MB"; }
  else if (v >= 1e3) { v /= 1e3; unit = "KB"; }
  if (!strcmp(unit, "B") || v >= 100) snprintf(out, cap, "%.0f %s", v, unit);
  else {
    snprintf(out, cap, "%.1f %s", v, unit);
    char *dot = strchr(out, '.');
    if (dot) *dot = ','; /* pt-BR decimal separator */
  }
}
static void duration_text(double seconds, char *out, size_t cap) {
  unsigned s = seconds < 0 ? 0 : (unsigned)(seconds + 0.5);
  if (s < 60) snprintf(out, cap, "%u s restantes", s);
  else if (s < 3600) snprintf(out, cap, "%u min %02u s restantes", s / 60, s % 60);
  else snprintf(out, cap, "%u h %02u min restantes", s / 3600, (s / 60) % 60);
}

/* ---------- iconography ---------- */

static vita2d_texture *logo_texture;
static void text_center(int cx, int y, unsigned color, float scale, const char *s) {
  text(cx - width(scale, s) / 2, y, color, scale, s);
}
static void bold_center(int cx, int y, unsigned color, float scale, const char *s) {
  bold(cx - width(scale, s) / 2, y, color, scale, s);
}
static float pulse(uint64_t now) {
  return 0.5f + 0.5f * __builtin_sinf((float)(now % 1600) / 1600.0f * 6.2831853f);
}
static void logo(int x, int y, float k) {
  if (logo_texture) {
    vita2d_draw_texture_scale(logo_texture, x, y, 0.5f * k, 0.5f * k);
    return;
  }
  thick_line(x, y, x + 11 * k, y + 20 * k, 5 * k, WHITE);
  thick_line(x + 11 * k, y + 20 * k, x + 22 * k, y, 5 * k, WHITE);
  vita2d_draw_fill_circle(x + 11 * k, y + 27 * k, 3.5f * k, AQUA);
}
static void wifi(int x, int y, bool online) {
  for (int i = 0; i < 4; i++) {
    int h = 4 + i * 4;
    rounded(x + i * 6, y + 16 - h, 4, h, 1, online ? TEXT : TRACK);
  }
}
static void battery(int x, int y) {
  int percent = scePowerGetBatteryLifePercent();
  bool charging = scePowerIsBatteryCharging();
  if (percent < 0) percent = 0;
  if (percent > 100) percent = 100;
  rounded(x, y, 30, 15, 4, TEXT);
  rounded(x + 2, y + 2, 26, 11, 3, BG);
  rounded(x + 31, y + 4, 3, 7, 1, TEXT);
  unsigned fill = charging ? GREEN : percent <= 15 ? WARN : TEXT;
  rounded(x + 3, y + 3, 24 * percent / 100.0f, 9, 2, fill);
}
typedef enum { GLYPH_CROSS, GLYPH_CIRCLE, GLYPH_SQUARE, GLYPH_TRIANGLE } Glyph;
/* PlayStation face button: a filled disc with the symbol in `ink`. */
static void glyph(int cx, int cy, Glyph g, float r, unsigned disc, unsigned ink) {
  vita2d_draw_fill_circle(cx, cy, r, disc);
  float k = r / 11.0f, t = 2.2f * k;
  switch (g) {
  case GLYPH_CROSS:
    thick_line(cx - 4.5f * k, cy - 4.5f * k, cx + 4.5f * k, cy + 4.5f * k, t, ink);
    thick_line(cx - 4.5f * k, cy + 4.5f * k, cx + 4.5f * k, cy - 4.5f * k, t, ink);
    break;
  case GLYPH_CIRCLE:
    for (int i = 0; i < 20; i++) {
      float a = i / 20.0f * 6.2831853f, b = (i + 1) / 20.0f * 6.2831853f;
      thick_line(cx + __builtin_cosf(a) * 4.8f * k, cy + __builtin_sinf(a) * 4.8f * k,
                 cx + __builtin_cosf(b) * 4.8f * k, cy + __builtin_sinf(b) * 4.8f * k, t * 0.8f, ink);
    }
    break;
  case GLYPH_SQUARE:
    vita2d_draw_rectangle(cx - 5 * k, cy - 5 * k, 10 * k, t, ink);
    vita2d_draw_rectangle(cx - 5 * k, cy + 5 * k - t, 10 * k, t, ink);
    vita2d_draw_rectangle(cx - 5 * k, cy - 5 * k, t, 10 * k, ink);
    vita2d_draw_rectangle(cx + 5 * k - t, cy - 5 * k, t, 10 * k, ink);
    break;
  case GLYPH_TRIANGLE:
    thick_line(cx, cy - 6 * k, cx - 6 * k, cy + 4 * k, t * 0.7f, ink);
    thick_line(cx, cy - 6 * k, cx + 6 * k, cy + 4 * k, t * 0.7f, ink);
    thick_line(cx - 6 * k, cy + 4 * k, cx + 6 * k, cy + 4 * k, t * 0.7f, ink);
    break;
  }
}
/* Footer control: a pill with the button and what it does. Returns the next x. */
static int chip(int x, int y, Glyph g, const char *label, bool primary) {
  int w = 48 + width(0.8f, label);
  rounded(x, y, w, 34, 17, primary ? AQUA : GLASS_HI);
  glyph(x + 18, y + 17, g, 11, primary ? INK : RGBA8(255, 255, 255, 60), primary ? WHITE : TEXT);
  bold(x + 36, y + 24, primary ? INK : TEXT, 0.8f, label);
  return x + w + 10;
}
static void folder_icon(int x, int y, unsigned c) {
  rounded(x, y, 9, 5, 1.5f, c);
  rounded(x, y + 3, 20, 13, 2.5f, c);
}
static void file_icon(int x, int y, unsigned c) {
  rounded(x, y, 30, 38, 6, c);
  vita2d_draw_rectangle(x + 20, y, 10, 10, RGBA8(0, 0, 0, 70));
}
static void check_badge(int cx, int cy, float r, unsigned color) {
  vita2d_draw_fill_circle(cx, cy, r + 7, (color & 0x00FFFFFFu) | 0x30000000u);
  vita2d_draw_fill_circle(cx, cy, r, color);
  thick_line(cx - r * 0.45f, cy, cx - r * 0.1f, cy + r * 0.38f, r * 0.17f, INK);
  thick_line(cx - r * 0.1f, cy + r * 0.38f, cx + r * 0.5f, cy - r * 0.35f, r * 0.17f, INK);
}
static void progress_bar(int x, int y, int w, int h, float fraction, unsigned color) {
  if (fraction < 0) fraction = 0;
  if (fraction > 1) fraction = 1;
  rounded(x, y, w, h, h / 2.0f, TRACK);
  if (fraction > 0) {
    float f = w * fraction < h ? h : w * fraction;
    rounded(x, y, f, h, h / 2.0f, color);
  }
}
static void spinner(int cx, int cy, float r, uint64_t now) {
  for (int i = 0; i < 10; i++) {
    float a = (float)i / 10 * 6.2831853f + (now % 1000) / 1000.0f * 6.2831853f;
    unsigned alpha = 40 + i * 21;
    float s = __builtin_sinf(a), c = __builtin_cosf(a);
    vita2d_draw_fill_circle(cx + c * r, cy + s * r, r * 0.2f, RGBA8(77, 238, 220, alpha));
  }
}
/* Glass panel: translucent fill with a faint top highlight, like iOS sheets. */
static void glass(int x, int y, int w, int h, int r, unsigned fill) {
  rounded(x, y, w, h, r, fill);
  rounded(x + r, y, w - 2 * r, 1, 0, RGBA8(255, 255, 255, 40));
}
/* Numbered instruction; `button` draws an inline face button after the text. */
static void step(int x, int y, int n, const char *title, const char *detail, bool next,
                 int button) {
  char number[4];
  snprintf(number, sizeof number, "%d", n);
  vita2d_draw_fill_circle(x + 15, y - 7, 15, next ? AQUA : GLASS_HI);
  bold_center(x + 15, y, next ? INK : TEXT, 0.85f, number);
  bold(x + 44, y, TEXT, 0.95f, title);
  if (button >= 0)
    glyph(x + 44 + width(0.95f, title) + 22, y - 7, (Glyph)button, 12, WHITE, INK);
  if (detail) text(x + 44, y + 24, MUTED, 0.78f, detail);
}
static void info_row(int x, int y, int w, const char *label, const char *value, unsigned color) {
  text(x, y, MUTED, 0.8f, label);
  char line[200];
  fit(line, sizeof line, value, 0.85f, w - width(0.8f, label) - 16);
  text_right(x + w, y, color, 0.85f, line);
}

/* ---------- QR ---------- */

static void draw_qr(const char *value, int cx, int cy, int max) {
  static uint8_t temp[qrcodegen_BUFFER_LEN_MAX], qr[qrcodegen_BUFFER_LEN_MAX];
  static char cached[350];
  static bool valid;
  if (!*value)
    return;
  if (strcmp(cached, value)) {
    snprintf(cached, sizeof cached, "%s", value);
    valid = qrcodegen_encodeText(value, temp, qr, qrcodegen_Ecc_MEDIUM,
                                 qrcodegen_VERSION_MIN, 10, qrcodegen_Mask_AUTO,
                                 true);
  }
  if (!valid)
    return;
  int size = qrcodegen_getSize(qr), scale = max / (size + 8),
      side = (size + 8) * scale;
  int x = cx - side / 2, y = cy - side / 2;
  rounded(x - 10, y - 10, side + 20, side + 20, 24, WHITE);
  for (int a = 0; a < size; a++)
    for (int b = 0; b < size; b++)
      if (qrcodegen_getModule(qr, a, b))
        vita2d_draw_rectangle(x + (a + 4) * scale, y + (b + 4) * scale, scale,
                              scale, DARK);
}

/* ---------- receiver threads ---------- */

static void *worker(void *obj) {
  server_run(obj);
  return NULL;
}
typedef struct {
  Server *server;
  char id[33], directory[VD_PATH_MAX];
  atomic_bool active;
} MoveJob;

static void *move_worker(void *context) {
  MoveJob *job = context;
  server_move_last(job->server, job->id, job->directory);
  atomic_store(&job->active, false);
  return NULL;
}
static unsigned load_folders(const char *directory, char names[32][121]) {
  VDDirectory *dir = vd_directory_open(directory);
  if (!dir) return 0;
  unsigned count = 0;
  VDDirEntry entry;
  while (count < 32 && vd_directory_next(dir, &entry) > 0) {
    char child[VD_PATH_MAX];
    int n = snprintf(child, sizeof child, "%s/%s", directory, entry.name);
    if (entry.directory && n > 0 && n < VD_PATH_MAX && remote_path_valid(child, true))
      snprintf(names[count++], 121, "%.120s", entry.name);
  }
  vd_directory_close(dir);
  return count;
}

/* Transfer rate measured on the console, independently of the iPhone. */
typedef struct {
  char id[33];
  uint64_t offset, at;
  double rate;
} Meter;
static void meter_feed(Meter *m, const char *id, uint64_t offset, uint64_t now) {
  if (strcmp(m->id, id) || offset < m->offset) {
    snprintf(m->id, sizeof m->id, "%s", id);
    m->offset = offset;
    m->at = now;
    m->rate = 0;
    return;
  }
  if (offset > m->offset && now > m->at) {
    double sample = (double)(offset - m->offset) * 1000.0 / (double)(now - m->at);
    m->rate = m->rate > 0 ? m->rate * 0.7 + sample * 0.3 : sample;
    m->offset = offset;
    m->at = now;
  } else if (now - m->at > 4000) {
    m->rate = 0; /* stalled: hide a stale speed */
  }
}

/* ---------- screens ---------- */

#define CARD_X 40
#define CARD_Y 84
#define CARD_W 880
#define CARD_H 376

static void draw_header(const char *status, unsigned dot, bool urgent, uint64_t free_bytes,
                        bool online, uint64_t now) {
  logo(30, 20, 1.0f);
  bold(70, 44, TEXT, 1.1f, "VitaDrop");
  if (status && *status) {
    int w = width(0.82f, status) + 46;
    int x = 480 - w / 2;
    rounded(x, 19, w, 34, 17, urgent ? RGBA8(255, 159, 10, (unsigned)(150 + 90 * pulse(now))) : GLASS_HI);
    vita2d_draw_fill_circle(x + 20, 36, 5, urgent ? WHITE : dot);
    bold(x + 33, 42, urgent ? INK : TEXT, 0.82f, status);
  }
  int x = 892;
  battery(x, 29);
  wifi(x - 34, 28, online);
  if (free_bytes) {
    char space[40], amount[24];
    size_text(free_bytes, amount, sizeof amount);
    snprintf(space, sizeof space, "%s livres", amount);
    text_right(x - 46, 43, MUTED, 0.75f, space);
  }
}

static void draw_qr_panel(const Snapshot *v) {
  int cx = 728, cy = 252;
  draw_qr(v->qr, cx, cy, 236);
  char endpoint[40];
  snprintf(endpoint, sizeof endpoint, "%s:%u", v->ip, v->port);
  text_center(cx, 410, MUTED, 0.75f, endpoint);
}

static void draw_welcome(const Snapshot *v) {
  int x = CARD_X + 40;
  if (!v->paired) {
    bold(x, 150, TEXT, 1.6f, "Conecte seu iPhone");
    text(x, 182, MUTED, 0.85f, "Leva só alguns segundos, uma única vez.");
    step(x, 236, 1, "Abra o VitaDrop no iPhone", NULL, false, -1);
    step(x, 290, 2, "Toque em Conectar e escaneie", "Aponte a câmera para o código ao lado.", false, -1);
    step(x, 354, 3, "Confirme aqui apertando", "O Vita avisa na hora certa.", true, GLYPH_CROSS);
  } else {
    bold(x, 150, TEXT, 1.6f, "iPhone conectado");
    text(x, 182, MUTED, 0.85f, "Tudo pronto. Agora é só enviar pelo iPhone.");
    step(x, 236, 1, "Escolha arquivos no iPhone", NULL, false, -1);
    step(x, 290, 2, "Toque em Enviar ao Vita", NULL, false, -1);
    step(x, 344, 3, "Autorize aqui apertando", "Uma vez só; depois o iPhone fica autorizado.", true, GLYPH_CROSS);
  }
  draw_qr_panel(v);
}

#define VISIT_MS 60000
typedef enum { CORE_ABSENT, CORE_BLOCKED, CORE_ALLOWED, CORE_ACTIVE } CoreState;
static CoreState core_state(void) {
  if (core_link_ready()) return CORE_ACTIVE;
  if (vd_file_type("ur0:tai/vitadrop_core.suprx") != 2 && vd_file_type("ux0:tai/vitadrop_core.suprx") != 2) return CORE_ABSENT;
  return core_link_armed() ? CORE_ALLOWED : CORE_BLOCKED;
}
static void draw_session(const Snapshot *v, uint64_t free_bytes, CoreState core) {
  int x = CARD_X + 40;
  check_badge(x + 34, 160, 30, GREEN);
  bold(x + 84, 156, TEXT, 1.5f, "Pronto para receber");
  text(x + 84, 186, MUTED, 0.85f, "iPhone autorizado. Os arquivos chegam sozinhos,");
  text(x + 84, 210, MUTED, 0.85f, "sem precisar apertar nada.");
  int y = 266, w = 800;
  glass(x - 12, y - 28, w + 24, 152, 18, RGBA8(255, 255, 255, 14));
  char value[64], amount[24];
  snprintf(value, sizeof value, "%s:%u", v->ip, v->port);
  info_row(x + 8, y, w - 16, "Endereço", value, TEXT);
  vita2d_draw_rectangle(x + 8, y + 14, w - 16, 1, LINE);
  info_row(x + 8, y + 44, w - 16, "Destino padrão", "ux0:/data/VitaDrop/received", TEXT);
  vita2d_draw_rectangle(x + 8, y + 58, w - 16, 1, LINE);
  size_text(free_bytes, amount, sizeof amount);
  snprintf(value, sizeof value, "%s livres", amount);
  info_row(x + 8, y + 88, w - 16, "Espaço no cartão", free_bytes ? value : "-", TEXT);
  if (*v->message && strcmp(v->message, "Pronto para receber") && strcmp(v->message, "iPhone pareado")) {
    char line[200];
    fit(line, sizeof line, v->message, 0.8f, 780);
    text(x, 440, AQUA, 0.8f, line);
  } else if (core == CORE_BLOCKED) {
    text(x, 440, WARN, 0.8f, "A campainha está desligada por segurança. Aperte triângulo para permitir uma tentativa.");
  } else if (core == CORE_ALLOWED) {
    text(x, 440, AQUA, 0.8f, "Campainha liberada: desligue e ligue o Vita para ela começar.");
  } else if (core == CORE_ACTIVE) {
    text(x, 440, AQUA, 0.8f, "Campainha ativa: pode sair do app. O iPhone abre o VitaDrop quando for enviar.");
  } else {
    text(x, 440, MUTED, 0.8f, "Para o iPhone abrir este app sozinho, instale o vitadrop_core.suprx (veja o tutorial).");
  }
}

static void draw_transfer(const Snapshot *v, const Meter *meter, const Meter *check, uint64_t now) {
  char line[300], a[24], b[24];
  int x = CARD_X + 40, right = CARD_X + CARD_W - 40;
  bool done = v->phase == VD_DONE && !v->verifying, error = v->phase == VD_ERROR && !v->verifying;
  bool verifying = v->verifying || (v->phase == VD_RECEIVING && v->size && v->offset >= v->size);
  unsigned accent = error ? WARN : done ? GREEN : AQUA;
  file_icon(x, 116, accent);
  fit(line, sizeof line, v->filename, 1.15f, 720);
  bold(x + 46, 138, TEXT, 1.15f, line);
  size_text(v->size, a, sizeof a);
  if (*v->destination) snprintf(line, sizeof line, "%s  ·  %s", a, v->destination);
  else snprintf(line, sizeof line, "%s", a);
  char shown[300];
  fit(shown, sizeof shown, line, 0.78f, 720);
  text(x + 46, 160, MUTED, 0.78f, shown);

  float fraction = v->size ? (float)((double)v->offset / (double)v->size) : 0;
  if (done) fraction = 1;
  if (v->verifying && v->verify_total)
    fraction = (float)((double)v->verify_done / (double)v->verify_total);
  char percent[16];
  snprintf(percent, sizeof percent, "%u%%", (unsigned)(fraction * 100));
  if (done) {
    check_badge(x + 30, 240, 28, GREEN);
    bold(x + 76, 236, TEXT, 1.5f, "Recebido e verificado");
    text(x + 76, 264, MUTED, 0.82f, "O arquivo chegou inteiro (SHA-256 conferido).");
  } else {
    bold(x, 266, accent, 3.0f, percent);
    const char *state = error ? "Interrompido" : verifying ? "Verificando integridade" : "Recebendo";
    bold(right - width(1.1f, state), 244, TEXT, 1.1f, state);
    if (verifying && !error) spinner(right - width(1.1f, state) - 22, 237, 10, now);
    if (error) {
      fit(line, sizeof line, v->message, 0.8f, 480);
      text_right(right, 270, WARN, 0.8f, line);
    } else text_right(right, 270, MUTED, 0.8f,
                      verifying ? "Conferindo cada byte no cartão" : "Mantenha os dois aparelhos por perto");
  }
  progress_bar(x, 296, right - x, 12, fraction, accent);

  /* Three facts, like an iOS stats row. */
  const Meter *active = v->verifying ? check : meter;
  uint64_t left = v->verifying ? v->verify_total - v->verify_done : v->size - v->offset;
  bool moving = ((v->phase == VD_RECEIVING && !verifying) || v->verifying) && active->rate > 0;
  char speed[40] = "-", eta[48] = "-", amount[64];
  if (moving) {
    size_text((uint64_t)active->rate, a, sizeof a);
    snprintf(speed, sizeof speed, "%s/s", a);
    duration_text((double)left / active->rate, eta, sizeof eta);
    char *suffix = strstr(eta, " restantes");
    if (suffix) *suffix = 0;
  }
  if (v->verifying) { size_text(v->verify_done, a, sizeof a); size_text(v->verify_total, b, sizeof b); }
  else { size_text(done ? v->size : v->offset, a, sizeof a); size_text(v->size, b, sizeof b); }
  snprintf(amount, sizeof amount, "%s de %s", a, b);
  const char *labels[3] = {"VELOCIDADE", "TEMPO RESTANTE", v->verifying ? "CONFERIDO" : "RECEBIDO"};
  const char *values[3] = {speed, done ? "Concluído" : eta, amount};
  int column = (right - x) / 3;
  for (int i = 0; i < 3; i++) {
    int cx = x + i * column;
    if (i) vita2d_draw_rectangle(cx - 16, 336, 1, 70, LINE);
    text(cx, 356, MUTED, 0.7f, labels[i]);
    bold(cx, 392, TEXT, 1.15f, values[i]);
  }
}

/* A modal decision: the screen dims and two large buttons say exactly what
 * each face button does, with a countdown. */
static void draw_request(const Snapshot *v, uint64_t now) {
  vita2d_draw_rectangle(0, 70, 960, 406, RGBA8(0, 0, 0, 120));
  int x = 170, y = 92, w = 620, h = 368, cx = x + w / 2;
  glass(x, y, w, h, 30, RGBA8(30, 36, 50, 245));
  vita2d_draw_fill_circle(cx, y + 56, 34, RGBA8(77, 238, 220, 50));
  logo(cx - 28, y + 28, 1.75f);
  const char *title = v->phase == VD_PAIR_REQUEST ? "Conectar este iPhone?"
                      : v->phase == VD_SESSION_REQUEST ? "Permitir envio de arquivos?"
                      : v->phase == VD_INSTALL_REQUEST ? (v->app_replaces ? "Substituir este app?" : "Instalar este app?")
                                                       : "Receber este arquivo?";
  bold_center(cx, y + 130, TEXT, 1.45f, title);
  char line[300];
  if (v->phase == VD_INSTALL_REQUEST) {
    char size[24];
    fit(line, sizeof line, v->app_title, 1.0f, w - 80);
    bold_center(cx, y + 158, AQUA, 1.0f, line);
    size_text(v->install_total, size, sizeof size);
    snprintf(line, sizeof line, "%s  ·  %s%s", v->app_id, size, v->app_replaces ? "  ·  já instalado" : "");
    text_center(cx, y + 179, MUTED, 0.78f, line);
    text_center(cx, y + 200, v->app_full_access ? WARN : MUTED, 0.8f,
                v->app_full_access ? "Pede acesso total ao console. Aceite só se confiar em quem fez."
                                   : "Acesso comum, sem controle total do console.");
  } else if (v->phase == VD_FILE_REQUEST && *v->filename) {
    fit(line, sizeof line, v->filename, 0.95f, w - 80);
    bold_center(cx, y + 166, AQUA, 0.95f, line);
  } else {
    const char *body = v->phase == VD_PAIR_REQUEST
                           ? "Um iPhone acabou de escanear o código deste Vita."
                           : "O iPhone poderá enviar, mover e apagar arquivos";
    text_center(cx, y + 164, MUTED, 0.88f, body);
    /* Consent must say how long it lasts: until revoked, not until quitting. */
    text_center(cx, y + 188, MUTED, 0.88f,
                v->phase == VD_SESSION_REQUEST ? "até você revogar o acesso com o botão círculo."
                                               : "Ele poderá enviar, mover e apagar arquivos até você revogar.");
  }
  if (v->confirmation_expiry_ms) {
    uint64_t left = v->confirmation_expiry_ms > now ? v->confirmation_expiry_ms - now : 0;
    char countdown[48];
    snprintf(countdown, sizeof countdown, "Responda em %u s", (unsigned)((left + 999) / 1000));
    progress_bar(x + 110, y + 214, w - 220, 6, (float)left / 90000.0f, left < 15000 ? WARN : AQUA);
    text_center(cx, y + 244, MUTED, 0.75f, countdown);
  }
  /* Primary action glows to draw the eye. */
  int bw = 250, bh = 62, by = y + h - 92, ax = cx - bw - 10, rx = cx + 10;
  float p = pulse(now);
  rounded(ax - 6, by - 6, bw + 12, bh + 12, 37, RGBA8(77, 238, 220, (unsigned)(40 + 70 * p)));
  rounded(ax, by, bw, bh, 31, AQUA);
  glyph(ax + 44, by + 31, GLYPH_CROSS, 17, INK, AQUA | 0xFF000000u);
  bold(ax + 76, by + 40, INK, 1.2f, "Aceitar");
  rounded(rx, by, bw, bh, 31, GLASS_HI);
  glyph(rx + 44, by + 31, GLYPH_CIRCLE, 17, RGBA8(255, 255, 255, 50), TEXT);
  bold(rx + 76, by + 40, TEXT, 1.2f, "Recusar");
}

static void draw_installing(const Snapshot *v, uint64_t now) {
  char line[300], a[24], b[24];
  spinner(480, 190, 26, now);
  fit(line, sizeof line, v->app_title, 1.4f, 760);
  bold_center(480, 262, TEXT, 1.4f, line);
  bool extracting = v->install_done + 1024 * 1024 < v->install_total;
  text_center(480, 294, MUTED, 0.88f, extracting ? "Preparando os arquivos" : "O Vita está criando a bolha");
  progress_bar(200, 322, 560, 12, v->install_total ? (float)((double)v->install_done / (double)v->install_total) : 0, AQUA);
  size_text(v->install_done, a, sizeof a);
  size_text(v->install_total, b, sizeof b);
  snprintf(line, sizeof line, "%s de %s", a, b);
  text_center(480, 360, MUTED, 0.8f, line);
  text_center(480, 410, WARN, 0.85f, "Não feche o app nem desligue o Vita.");
}

static void draw_moving(uint64_t now) {
  spinner(480, 230, 26, now);
  bold_center(480, 300, TEXT, 1.4f, "Movendo arquivo");
  text_center(480, 332, MUTED, 0.85f, "Copiando e conferindo. Não feche o app.");
}

static void draw_folder_menu(const char *folder, char names[32][121],
                             unsigned count, unsigned selection) {
  char line[300];
  int x = CARD_X + 40;
  bold(x, 140, TEXT, 1.5f, "Mover para...");
  folder_icon(x, 156, AQUA);
  fit(line, sizeof line, folder, 0.8f, 700);
  text(x + 30, 170, AQUA, 0.8f, line);
  if (!count) text(x, 236, MUTED, 0.85f, "Nenhuma subpasta aqui. Use Mover aqui para escolher esta pasta.");
  unsigned first = selection > 4 ? selection - 4 : 0;
  for (unsigned i = first; i < count && i < first + 5; i++) {
    int y = 190 + (i - first) * 52;
    bool on = i == selection;
    rounded(x - 10, y, CARD_W - 60, 46, 14, on ? AQUA : RGBA8(255, 255, 255, 14));
    folder_icon(x + 8, y + 15, on ? INK : MUTED);
    fit(line, sizeof line, names[i], 0.9f, 680);
    (on ? bold : text)(x + 42, y + 30, on ? INK : TEXT, 0.9f, line);
    if (on) text_right(x + CARD_W - 90, y + 30, INK, 0.9f, ">");
  }
}

static void draw_boot(const StartupDiagnostic *d, const char *ip, uint64_t now) {
  spinner(480, 210, 24, now);
  bold_center(480, 280, TEXT, 1.4f, "Ligando o receptor");
  text_center(480, 312, MUTED, 0.88f, d->stage);
  char detail[120];
  snprintf(detail, sizeof detail, "%s  %08X  ·  Sistema %08X  ·  IP %s", d->operation,
           (unsigned)d->code, (unsigned)d->platform_code, *ip ? ip : "-");
  text_center(480, 420, RGBA8(255, 255, 255, 90), 0.68f, detail);
}

int main(void) {
  // CPU at 444 MHz speeds TLS and SHA-256. Bus and GPU crossbar stay at their
  // defaults: raising them caused a GPU crash on a Vita Slim (0.1.10).
  scePowerSetArmClockFrequency(444);
  vita2d_init();
  vita2d_set_clear_color(BG);
  vita2d_set_vblank_wait(1);
  font = vita2d_load_default_pgf();
  vita2d_texture *landscape = vita2d_load_PNG_file("app0:/landscape.png");
  logo_texture = vita2d_load_PNG_file("app0:/logo.png");
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_DIGITAL);
  Server *server = NULL;
  pthread_t thread;
  bool running = false;
  char ip[16] = "";
  uint32_t previous = 0;
  bool quit = false;
  Snapshot view = {0};
  bool folder_menu = false, move_joinable = false;
  char folder[VD_PATH_MAX] = "ux0:/data", names[32][121];
  unsigned folder_count = 0, selection = 0;
  MoveJob move_job = {0};
  pthread_t move_thread;
  uint64_t next_network_check = 0, next_boot_attempt = 0, next_space_check = 0;
  uint64_t free_bytes = 0;
  Meter meter = {0}, check = {0};
  StartupDiagnostic diagnostic = {"Inicializando", "-", 0, 0};
  Mdns *mdns = NULL;
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(CORE_DATA, 0777);
  CoreState plugin = CORE_ABSENT;
  uint64_t next_plugin_check = 0;
  /* Opened by the iPhone, not by a person: leave by itself when done. Any
   * button means someone is here, and the app stays. */
  bool visiting = core_link_take_ring();
  uint64_t leave_at = vd_now_ms() + VISIT_MS;
  while (!quit) {
    if (!server && vd_now_ms() >= next_boot_attempt) {
      next_boot_attempt = vd_now_ms() + 1000;
      vd_error_reset();
      int result = vd_network_init();
      if (result < 0)
        diagnostic = (StartupDiagnostic){
            "Inicializacao rede", vd_last_operation(), result, vd_last_error()};
      else {
        result = vd_ip_address(ip);
        if (result < 0 || !*ip || !strcmp(ip, "0.0.0.0"))
          diagnostic = (StartupDiagnostic){
              "Aguardando Wi-Fi", vd_last_operation(), result, vd_last_error()};
        else {
          ServerOptions options = {.base = "ux0:data/VitaDrop", .bind_ip = "0.0.0.0",
                                   .display_ip = ip, .port = 53481};
          server = server_create(&options, &diagnostic);
        }
      }
      if (server) {
        pthread_attr_t attr;
        pthread_attr_init(&attr);
        pthread_attr_setstacksize(&attr, 512 * 1024);
        result = pthread_create(&thread, &attr, worker, server);
        running = result == 0;
        pthread_attr_destroy(&attr);
        if (!running) {
          diagnostic = (StartupDiagnostic){"Thread receptor", "pthread_create",
                                           result, 0};
          server_destroy(server);
          server = NULL;
        } else {
          Snapshot started;
          server_snapshot(server, &started);
          mdns = mdns_start(started.fingerprint, started.port, MDNS_PORT, NULL);
        }
      }
    }
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    uint32_t pressed = pad.buttons & ~previous;
    previous = pad.buttons;
    if (move_joinable && !atomic_load(&move_job.active)) {
      pthread_join(move_thread, NULL);
      move_joinable = false;
    }
    if (pressed) visiting = false;
    if (visiting) {
      if (server && (!server_idle(server) || view.phase == VD_PAIR_REQUEST || view.phase == VD_SESSION_REQUEST))
        leave_at = vd_now_ms() + VISIT_MS;
      if (vd_now_ms() >= leave_at) quit = true;
    }
    if ((pressed & SCE_CTRL_START) && !atomic_load(&move_job.active) && view.phase != VD_INSTALLING)
      quit = true;
    if (!server && (pressed & SCE_CTRL_SQUARE))
      next_boot_attempt = 0;
    if (server) {
      if (folder_menu) {
        if ((pressed & SCE_CTRL_UP) && selection > 0) selection--;
        if ((pressed & SCE_CTRL_DOWN) && selection + 1 < folder_count) selection++;
        if (pressed & SCE_CTRL_CROSS && folder_count) {
          char child[VD_PATH_MAX];
          int n = snprintf(child, sizeof child, "%s/%s", folder, names[selection]);
          if (n > 0 && n < VD_PATH_MAX) strcpy(folder, child);
          selection = 0;
          folder_count = load_folders(folder, names);
        }
        if (pressed & SCE_CTRL_CIRCLE) {
          char *slash = strrchr(folder, '/');
          if (slash && strchr(folder, '/') != slash) {
            *slash = 0;
            selection = 0;
            folder_count = load_folders(folder, names);
          } else folder_menu = false;
        }
        if (pressed & (SCE_CTRL_LTRIGGER | SCE_CTRL_RTRIGGER)) {
          const char *other = !strncmp(folder, "ux0:", 4) ? "uma0:/data" : "ux0:/data";
          if (vd_file_type(other) == 1) {
            strcpy(folder, other);
            selection = 0;
            folder_count = load_folders(folder, names);
          }
        }
        if (pressed & SCE_CTRL_SQUARE) {
          folder_menu = false;
          move_job.server = server;
          strcpy(move_job.id, view.transfer_id);
          strcpy(move_job.directory, folder);
          atomic_store(&move_job.active, true);
          move_joinable = pthread_create(&move_thread, NULL, move_worker, &move_job) == 0;
          if (!move_joinable) atomic_store(&move_job.active, false);
        }
      } else if (!atomic_load(&move_job.active)) {
        if ((pressed & SCE_CTRL_TRIANGLE) && plugin == CORE_BLOCKED && view.phase == VD_READY) {
          core_link_arm();
          next_plugin_check = 0;
        }
        if (pressed & SCE_CTRL_CROSS) server_decide(server, true);
        if (pressed & SCE_CTRL_CIRCLE) server_decide(server, false);
        if (pressed & SCE_CTRL_SQUARE) {
          if (view.phase == VD_DONE && server_idle(server)) {
            folder_menu = true;
            strcpy(folder, "ux0:/data");
            selection = 0;
            folder_count = load_folders(folder, names);
          } else server_refresh_pair(server);
        }
      }
      if (!folder_menu) server_snapshot(server, &view);
      if (vd_now_ms() >= next_network_check) {
        next_network_check = vd_now_ms() + 2000;
        char current[16];
        /* Sleep and the PS button can kill the listening socket too. */
        if (vd_ip_address(current) == 0 && strcmp(current, "0.0.0.0") &&
            (strcmp(current, view.ip) || server_listener_lost(server)) && server_idle(server) && !move_joinable && !folder_menu) {
          mdns_stop(mdns);
          mdns = NULL;
          server_stop(server);
          if (running)
            pthread_join(thread, NULL);
          server_destroy(server);
          server = NULL;
          running = false;
          next_boot_attempt = 0;
          continue;
        }
      }
      if (view.pair_expiry_ms && vd_now_ms() >= view.pair_expiry_ms)
        server_refresh_pair(server);
    }
    uint64_t now = vd_now_ms();
    if (now >= next_plugin_check) {
      next_plugin_check = now + 5000;
      plugin = core_state();
      if (!visiting) core_link_take_ring(); /* a ring that found the app open */
    }
    if (now >= next_space_check) {
      /* Cheap device query; refreshed slowly so it never competes with I/O. */
      next_space_check = now + (view.phase == VD_RECEIVING ? 3000 : 8000);
      uint64_t bytes;
      if (vd_free_space("ux0:", &bytes) == 0) free_bytes = bytes;
    }
    meter_feed(&meter, view.transfer_id, view.offset, now);
    meter_feed(&check, view.verifying ? "verify" : "", view.verify_done, now);
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);

    vita2d_start_drawing();
    vita2d_clear_screen();
    if (landscape) {
      vita2d_draw_texture_scale(landscape, 0, 0, 960.0f / 420.0f, 544.0f / 236.0f);
      vita2d_draw_rectangle(0, 0, 960, 544, RGBA8(6, 12, 26, 60));
    }
    bool moving = atomic_load(&move_job.active);
    bool request = server && !folder_menu && !moving &&
                   (view.phase == VD_PAIR_REQUEST || view.phase == VD_SESSION_REQUEST ||
                    view.phase == VD_FILE_REQUEST || view.phase == VD_INSTALL_REQUEST);
    bool installing = server && !folder_menu && !moving && view.phase == VD_INSTALLING;
    bool transfer = server && view.phase != VD_INSTALLING && view.phase != VD_INSTALL_REQUEST && (view.verifying || (view.filename[0] && (view.phase == VD_RECEIVING ||
                               view.phase == VD_DONE || view.phase == VD_ERROR)));
    bool verifying = view.verifying || (view.phase == VD_RECEIVING && view.size && view.offset >= view.size);
    const char *status = "Desconectado";
    unsigned dot = MUTED;
    if (!server) status = "Ligando", dot = WARN;
    else if (request) status = "Aperte X para aceitar", dot = WARN;
    else if (folder_menu) status = "Escolha uma pasta", dot = AQUA;
    else if (moving) status = "Movendo", dot = AQUA;
    else if (installing) status = "Instalando", dot = AQUA;
    else if (transfer && verifying) status = "Verificando", dot = AQUA;
    else if (transfer && view.phase == VD_RECEIVING) status = "Recebendo", dot = AQUA;
    else if (transfer && view.phase == VD_DONE) status = "Concluído", dot = GREEN;
    else if (transfer && view.phase == VD_ERROR) status = "Interrompido", dot = WARN;
    else if (view.session_active) status = "iPhone autorizado", dot = GREEN;
    else if (view.paired) status = "Aguardando o iPhone", dot = AQUA;
    else status = "Não conectado", dot = MUTED;
    draw_header(status, dot, request, free_bytes, server != NULL, now);
    glass(CARD_X, CARD_Y, CARD_W, CARD_H, 28, CARD);

    int fx = 40, fy = 488;
    if (folder_menu) {
      draw_folder_menu(folder, names, folder_count, selection);
      fx = chip(fx, fy, GLYPH_SQUARE, "Mover aqui", true);
      fx = chip(fx, fy, GLYPH_CROSS, "Abrir", false);
      fx = chip(fx, fy, GLYPH_CIRCLE, "Voltar", false);
      text(fx + 6, fy + 23, MUTED, 0.75f, "L / R  outro cartão");
    } else if (server) {
      if (moving) draw_moving(now);
      else if (installing) draw_installing(&view, now);
      else if (transfer) draw_transfer(&view, &meter, &check, now);
      else if (view.session_active) draw_session(&view, free_bytes, plugin);
      else draw_welcome(&view);
      if (request) {
        draw_request(&view, now);
        fx = chip(fx, fy, GLYPH_CROSS, "Aceitar", true);
        chip(fx, fy, GLYPH_CIRCLE, "Recusar", false);
      } else if (!moving && !installing) {
        if (view.phase == VD_DONE) fx = chip(fx, fy, GLYPH_SQUARE, "Mover para pasta", true);
        else fx = chip(fx, fy, GLYPH_SQUARE, "Novo código QR", false);
        if (view.session_active) fx = chip(fx, fy, GLYPH_CIRCLE, "Revogar acesso", false);
        if (view.session_active && plugin == CORE_BLOCKED && view.phase == VD_READY)
          chip(fx, fy, GLYPH_TRIANGLE, "Permitir campainha", false);
      }
    } else {
      draw_boot(&diagnostic, ip, now);
      chip(fx, fy, GLYPH_SQUARE, "Tentar de novo", true);
    }
    int sw = width(0.75f, "Sair") + 84;
    if (visiting && leave_at - now < VISIT_MS - 3000 && !request) {
      char line[80];
      snprintf(line, sizeof line, "Fecha em %u s. Aperte um botão para manter.",
               leave_at > now ? (unsigned)((leave_at - now + 999) / 1000) : 0);
      text_right(920 - sw - 16, fy + 23, AQUA, 0.75f, line);
    }
    rounded(920 - sw, fy, sw, 34, 17, GLASS_HI);
    rounded(920 - sw + 8, fy + 7, 56, 20, 10, RGBA8(255, 255, 255, 60));
    bold_center(920 - sw + 36, fy + 22, TEXT, 0.6f, "START");
    text(920 - sw + 72, fy + 23, TEXT, 0.75f, "Sair");
    vita2d_end_drawing();
    vita2d_swap_buffers();
    if (!server)
      vd_sleep_ms(200);
  }
  if (move_joinable) pthread_join(move_thread, NULL);
  mdns_stop(mdns);
  if (server) {
    server_stop(server);
    if (running)
      pthread_join(thread, NULL);
    server_destroy(server);
  }
  if (landscape) vita2d_free_texture(landscape);
  if (logo_texture) vita2d_free_texture(logo_texture);
  if (font)
    vita2d_free_pgf(font);
  vita2d_fini();
  sceKernelExitProcess(0);
  return 0;
}
