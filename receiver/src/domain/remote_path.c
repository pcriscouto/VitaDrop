#include "remote_path.h"
#include "file_name.h"
#include <string.h>
#include <strings.h>

bool remote_path_valid(const char *path, bool write) {
  if (!path || strlen(path) > 380) return false;
  bool user_volume = !strncmp(path, "ux0:", 4) || !strncmp(path, "uma0:", 5);
  bool system_volume = !strncmp(path, "ur0:", 4);
  if (!user_volume && !system_volume) return false;
  if (write && !user_volume) return false;
  const char *p = strchr(path, ':') + 1;
  if (!*p) return !write;
  if (*p++ != '/') return false;
  if (!*p) return false;
  unsigned depth = 0;
  while (*p) {
    const char *end = strchr(p, '/');
    size_t n = end ? (size_t)(end - p) : strlen(p);
    if (!n || n > 120 || p[0] == '.' || p[n-1] == ' ' || p[n-1] == '.')
      return false;
    char component[VD_FILE_NAME_MAX + 1];
    memcpy(component, p, n);
    component[n] = 0;
    if (!valid_name(component)) return false;
    if (depth == 0 && write) {
      const char *protected[] = {"app", "appmeta", "license", "tai", "system", "user", "patch", "addcont"};
      for (unsigned i = 0; i < sizeof protected / sizeof *protected; i++)
        if (strlen(protected[i]) == n && !strncasecmp(protected[i], p, n))
          return false;
    }
    if (n == 8 && !strncasecmp(p, "VitaDrop", n) && (depth == 1 || depth == 0)) {
      if (end) {
        const char *child = end + 1;
        const char *slash = strchr(child, '/');
        size_t length = slash ? (size_t)(slash-child) : strlen(child);
        const char *blocked[] = {"state", "identity.bin", "identity.new", "client.tokens", "storage-probe.txt",
                                 "trust.state", "core.pause", "core.busy", "core.yielded",
                                 "core.installed", "core.armed", "core.log", "trash"};
        for (unsigned i = 0; i < sizeof blocked / sizeof *blocked; i++)
          if (strlen(blocked[i]) == length && !strncasecmp(child, blocked[i], length))
            return false;
      }
      if (write && !end) return false;
    }
    depth++;
    if (!end) return true;
    p = end + 1;
    if (!*p) return false;
  }
  return true;
}
