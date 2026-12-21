#ifndef VITADROP_SERVER_H
#define VITADROP_SERVER_H
#include "storage.h"
typedef enum {
  VD_READY,
  VD_PAIR_REQUEST,
  VD_FILE_REQUEST,
  VD_SESSION_REQUEST,
  VD_RECEIVING,
  VD_DONE,
  VD_ERROR
} Phase;
typedef struct {
  Phase phase;
  char qr[350], ip[16], fingerprint[65], filename[VD_NAME_MAX + 1], message[160], destination[VD_PATH_MAX], transfer_id[33];
  uint64_t size, offset, pair_expiry_ms, confirmation_expiry_ms;
  uint16_t port;
  bool paired, session_active, verifying, headless;
  uint64_t verify_done, verify_total;
} Snapshot;
typedef struct Server Server;
typedef struct {
  const char *stage, *operation;
  int code, platform_code;
} StartupDiagnostic;
typedef struct {
  const char *base, *bind_ip, *display_ip;
  uint16_t port;
  /* Tests only: every confirmation is accepted at once. */
  bool auto_confirm;
  uint64_t test_pair_lifetime_ms;
  /* The background core has no screen. It never pairs and never asks for X:
   * it serves only an iPhone whose trust was granted with X in the app. */
  bool headless;
} ServerOptions;
Server *server_create(const ServerOptions *options, StartupDiagnostic *diagnostic);
void server_run(Server *server);
void server_stop(Server *server);
/* Stops only between requests, atomically: false when one is in flight. */
bool server_stop_if_idle(Server *server);
void server_destroy(Server *server);
void server_snapshot(Server *server, Snapshot *out);
void server_decide(Server *server, bool accept);
int server_refresh_pair(Server *server);
bool server_idle(Server *server);
/* The listening socket stopped working, as happens when the console sleeps. */
bool server_listener_lost(Server *server);
int server_move_last(Server *server, const char *id, const char *directory);
#endif
