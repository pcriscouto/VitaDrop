#ifndef VITADROP_CORE_LINK_H
#define VITADROP_CORE_LINK_H
#include <stdbool.h>
#include <stdint.h>

/* The VitaDrop app and the background core share one port, one identity and
 * one data folder, so only one of them serves at a time. While the app is
 * open it keeps a heartbeat in core.pause; the core sees it, finishes the
 * request in flight (saying so in core.busy), closes its port and marks
 * core.yielded; the app starts serving only then. When the app
 * quits, or its heartbeat stops for CORE_LINK_STALE_MS (a crash), the core
 * takes the port back. Files are used because the two live in different
 * processes and nothing else is shared between them without a kernel plugin. */
#define CORE_LINK_HEARTBEAT_MS 5000
#define CORE_LINK_STALE_MS 20000

/* App side. */
void core_link_claim(const char *base);   /* call at start and every heartbeat */
void core_link_release(const char *base); /* call at exit */
bool core_link_yielded(const char *base);

/* A counter file seen from the other process; fresh while it keeps changing. */
typedef struct {
  char last[24];
  uint64_t changed_ms;
  bool seen;
} CoreLinkWatch;
typedef struct {
  CoreLinkWatch busy;
  uint64_t started_ms;
  bool finishing; /* the core is ending a request */
} CoreLinkWait;
/* True while the app must not serve yet. Returns at once when no core was
 * ever installed, and gives up after a few seconds on one that is silent. */
bool core_link_must_wait(const char *base, CoreLinkWait *wait, uint64_t now_ms);

/* Permission for one start of the background core, which runs inside the
 * console's home screen: a fault there stops the console from booting. The core
 * spends it before doing anything and earns it back only after running well, so
 * after a crash the next boot finds none and the core stays out of the way. */
bool core_link_armed(const char *base);
int core_link_arm(const char *base, bool armed);

/* Core side. */
bool core_link_app_active(const char *base, CoreLinkWatch *watch, uint64_t now_ms);
void core_link_set_yielded(const char *base, bool yielded);
void core_link_mark_installed(const char *base);
void core_link_report_busy(const char *base, bool busy);
#endif
