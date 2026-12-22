#include "domain/doorbell.h"
#include "infrastructure/mdns.h"
#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The doorbell plugin's protocol on a plain socket. "Opening the app" prints a
 * line; a file named "busy" in the data folder stands for another app open. */
static int ring_loop(const char *base, uint16_t port) {
  Doorbell bell = {0};
  int s = vd_udp_open(port, false);
  if (s < 0)
    return 1;
  printf("BELL %u\n", (unsigned)port);
  fflush(stdout);
  for (;;) {
    uint8_t in[DOORBELL_PACKET], out[DOORBELL_PACKET], random[16];
    char key[DOORBELL_KEY], path[VD_PATH_MAX];
    uint32_t ip;
    uint16_t from;
    int n = vd_udp_recv(s, in, sizeof in, &ip, &from);
    if (n <= 0)
      continue;
    bool known = false;
    if (doorbell_is_ring(in, n)) {
      snprintf(path, sizeof path, "%s/trust.state", base);
      int fd = vd_open(path, VD_READ);
      if (fd >= 0) {
        known = vd_read(fd, key, sizeof key) == DOORBELL_KEY;
        vd_close(fd);
      }
    }
    vd_random(random, sizeof random);
    int reply = 0;
    if (doorbell_receive(&bell, in, n, vd_now_ms(), known ? key : NULL, random, out, &reply)) {
      char answer;
      snprintf(path, sizeof path, "%s/busy", base);
      if (doorbell_should_open(&bell, vd_now_ms(), vd_size(path) >= 0, &answer)) {
        printf("OPEN\n");
        fflush(stdout);
      }
      reply = doorbell_answer(answer, out);
    }
    if (reply)
      vd_udp_send(s, out, (size_t)reply, ip, from);
  }
}

int main(int argc, char **argv) {
  const char *base = NULL, *ip = "127.0.0.1"; /* a LAN address, to try discovery as on the console */
  uint64_t port = 53481, lifetime = 0, mdns_port = 0, bell = 0;
  bool confirm = false;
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
      ip = argv[++i];
    } else if (!strcmp(argv[i], "--auto-confirm"))
      confirm = true;
    else if (!strcmp(argv[i], "--doorbell") && i + 1 < argc) {
      if (!parse_u64(argv[++i], &bell) || !bell || bell > 65535)
        return 2;
    }
    else
      return 2;
  }
  if (!base || (!confirm && !bell)) {
    fprintf(stderr,
            "Usage: vitadrop-host --data DIR [--port N] [--mdns-port N] [--ip A] "
            "(--auto-confirm | --doorbell N)\n");
    return 2;
  }
  if (bell)
    return ring_loop(base, (uint16_t)bell);
  StartupDiagnostic diagnostic;
  ServerOptions options = {.base = base, .bind_ip = ip, .display_ip = ip,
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
  Mdns *mdns = mdns_port ? mdns_start(view.fingerprint, view.port, (uint16_t)mdns_port, ip) : NULL;
  printf("PAIR %s\n", view.qr);
  fflush(stdout);
  server_run(s);
  mdns_stop(mdns);
  server_destroy(s);
  return 0;
}
