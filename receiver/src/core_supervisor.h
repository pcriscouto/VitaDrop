#ifndef VITADROP_CORE_SUPERVISOR_H
#define VITADROP_CORE_SUPERVISOR_H
#include <stdbool.h>
#include <stdint.h>

/* Runs the receiver without a screen for as long as *stop stays false: waits
 * for Wi-Fi, serves the paired iPhone, advertises itself over Bonjour, steps
 * aside while the VitaDrop app is open and restarts when the address changes. */
typedef struct {
  const char *base;
  const char *bind_ip;  /* "0.0.0.0" on the Vita */
  const char *fixed_ip; /* NULL on the Vita: use the Wi-Fi address */
  uint16_t port, mdns_port;
  volatile bool *stop;
  /* How long to run without a fault before the next start is allowed. */
  uint64_t steady_ms;
  /* Called about twice a second; busy is true during a request. */
  void (*tick)(bool busy);
  /* Optional log of state changes, for a console with no screen. */
  void (*log)(const char *line);
} CoreConfig;

void core_supervise(const CoreConfig *config);
#endif
