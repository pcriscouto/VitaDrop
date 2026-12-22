#include "core_supervisor.h"
#include "infrastructure/mdns.h"
#include "server.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static volatile bool stop_requested;
static void on_signal(int sig) {
  (void)sig;
  stop_requested = true;
}
static void log_line(const char *line) {
  fprintf(stderr, "core: %s\n", line);
}

int main(int argc, char **argv) {
  const char *base = NULL, *ip = "127.0.0.1";
  uint64_t port = 53481, lifetime = 0, mdns_port = 0;
  bool confirm = false, core = false;
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--data") && i + 1 < argc)
      base = argv[++i];
    else if (!strcmp(argv[i], "--port") && i + 1 < argc) {
      if (!parse_u64(argv[++i], &port) || port > 65535)
        return 2;
    } else if (!strcmp(argv[i], "--pair-ttl-ms") && i + 1 < argc) {
      if (!parse_u64(argv[++i], &lifetime) || !lifetime || lifetime > 300000)
        return 2;
    } else if (!strcmp(argv[i], "--mdns-port") && i + 1 < argc) {
      if (!parse_u64(argv[++i], &mdns_port) || !mdns_port || mdns_port > 65535)
        return 2;
    } else if (!strcmp(argv[i], "--ip") && i + 1 < argc) {
      ip = argv[++i]; /* a LAN address, to try discovery as on the console */
    } else if (!strcmp(argv[i], "--auto-confirm"))
      confirm = true;
    else if (!strcmp(argv[i], "--core"))
      core = true;
    else
      return 2;
  }
  if (!base || (!confirm && !core)) {
    fprintf(stderr,
            "Usage: vitadrop-host --data DIR [--port N] [--mdns-port N] [--ip A] "
            "(--auto-confirm | --core)\n");
    return 2;
  }
  if (core) {
    signal(SIGTERM, on_signal);
    signal(SIGINT, on_signal);
    /* The background core's supervisor, as it runs inside SceShell. */
    if (!port || !mdns_port)
      return 2;
    vd_network_init();
    printf("CORE %u\n", (unsigned)port);
    fflush(stdout);
    CoreConfig config = {.base = base, .bind_ip = ip, .fixed_ip = ip,
                         .port = (uint16_t)port, .mdns_port = (uint16_t)mdns_port,
                         .steady_ms = 2000, .stop = &stop_requested, .log = log_line};
    core_supervise(&config);
    return 0;
  }
  StartupDiagnostic diagnostic;
  ServerOptions options = {.base = base, .bind_ip = "127.0.0.1", .display_ip = "127.0.0.1",
                           .port = (uint16_t)port, .auto_confirm = confirm,
                           .test_pair_lifetime_ms = lifetime};
  Server *s = server_create(&options, &diagnostic);
  if (!s) {
    fprintf(
        stderr,
        "Failed to initialize receiver: %s %s code=0x%08x platform=0x%08x\n",
        diagnostic.stage, diagnostic.operation, (unsigned)diagnostic.code,
        (unsigned)diagnostic.platform_code);
    return 1;
  }
  Snapshot view;
  server_snapshot(s, &view);
  Mdns *mdns = mdns_port ? mdns_start(view.fingerprint, view.port, (uint16_t)mdns_port, "127.0.0.1") : NULL;
  printf("PAIR %s\n", view.qr);
  fflush(stdout);
  server_run(s);
  mdns_stop(mdns);
  server_destroy(s);
  return 0;
}
