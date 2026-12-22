#include "core_link.h"
#include "../platform.h"
#include <stdio.h>
#include <string.h>

static void file(const char *base, const char *name, char out[VD_PATH_MAX]) {
  snprintf(out, VD_PATH_MAX, "%s/%s", base, name);
}

static void beat(const char *base, const char *name) {
  static unsigned counter;
  char path[VD_PATH_MAX], text[24];
  file(base, name, path);
  int n = snprintf(text, sizeof text, "%u", ++counter);
  int fd = vd_open(path, VD_WRITE | VD_CREATE | VD_TRUNCATE);
  if (fd < 0)
    return;
  vd_write(fd, text, (size_t)n);
  vd_close(fd);
}

static bool beating(const char *base, const char *name, CoreLinkWatch *w,
                    uint64_t now, uint64_t stale_ms) {
  char path[VD_PATH_MAX], text[24] = {0};
  file(base, name, path);
  int fd = vd_open(path, VD_READ);
  if (fd < 0) {
    w->seen = false;
    return false;
  }
  int n = vd_read(fd, text, sizeof text - 1);
  vd_close(fd);
  text[n < 0 ? 0 : n] = 0;
  if (!w->seen || strcmp(text, w->last)) {
    memcpy(w->last, text, sizeof w->last);
    w->changed_ms = now;
    w->seen = true;
  }
  return now - w->changed_ms < stale_ms;
}

void core_link_claim(const char *base) { beat(base, "core.pause"); }

void core_link_release(const char *base) {
  char path[VD_PATH_MAX];
  file(base, "core.pause", path);
  vd_remove(path);
}

bool core_link_yielded(const char *base) {
  char path[VD_PATH_MAX];
  file(base, "core.yielded", path);
  return vd_size(path) >= 0;
}

/* A heartbeat that stopped means the app crashed: serve again. */
bool core_link_app_active(const char *base, CoreLinkWatch *w, uint64_t now) {
  return beating(base, "core.pause", w, now, CORE_LINK_STALE_MS);
}

static void touch(const char *path) {
  int fd = vd_open(path, VD_WRITE | VD_CREATE | VD_TRUNCATE);
  if (fd >= 0)
    vd_close(fd);
}

void core_link_set_yielded(const char *base, bool yielded) {
  char path[VD_PATH_MAX];
  file(base, "core.yielded", path);
  if (yielded)
    touch(path);
  else
    vd_remove(path);
}

bool core_link_must_wait(const char *base, CoreLinkWait *w, uint64_t now) {
  char path[VD_PATH_MAX];
  w->finishing = false;
  if (core_link_yielded(base))
    return false;
  file(base, "core.installed", path);
  if (vd_size(path) < 0)
    return false;
  if (!w->started_ms)
    w->started_ms = now;
  w->finishing = beating(base, "core.busy", &w->busy, now, 4000);
  return w->finishing || now - w->started_ms < 5000;
}

void core_link_mark_installed(const char *base) {
  char path[VD_PATH_MAX];
  file(base, "core.installed", path);
  touch(path);
}

void core_link_report_busy(const char *base, bool busy) {
  char path[VD_PATH_MAX];
  if (busy) {
    beat(base, "core.busy");
    return;
  }
  file(base, "core.busy", path);
  vd_remove(path);
}

bool core_link_armed(const char *base) {
  char path[VD_PATH_MAX];
  file(base, "core.armed", path);
  return vd_size(path) >= 0;
}

int core_link_arm(const char *base, bool armed) {
  char path[VD_PATH_MAX];
  file(base, "core.armed", path);
  if (armed)
    touch(path);
  else
    vd_remove(path);
  /* It must reach the card: what follows may take the console down. */
  if (vd_sync_dir(base) < 0 || core_link_armed(base) != armed)
    return -1;
  return 0;
}
