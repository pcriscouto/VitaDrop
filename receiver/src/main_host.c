#include "server.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int main(int argc, char **argv) {
  const char *base = NULL;
  uint64_t port = 53481;
  uint64_t lifetime = 0;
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
    } else if (!strcmp(argv[i], "--auto-confirm"))
      confirm = true;
    else
      return 2;
  }
  if (!base || !confirm) {
    fprintf(stderr,
            "Usage: vitadrop-host --data DIR [--port N] --auto-confirm\n");
    return 2;
  }
  StartupDiagnostic diagnostic;
  Server *s = server_create(base, "127.0.0.1", "127.0.0.1", (uint16_t)port,
                            true, lifetime, &diagnostic);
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
  printf("PAIR %s\n", view.qr);
  fflush(stdout);
  server_run(s);
  server_destroy(s);
  return 0;
}
