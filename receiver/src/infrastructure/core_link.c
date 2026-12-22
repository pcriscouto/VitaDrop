#include "core_link.h"
#include "../platform.h"

bool core_link_armed(void) { return vd_size(CORE_ARMED) >= 0 || vd_size(CORE_RETRY) >= 0; }

int core_link_arm(void) {
  int fd = vd_open(CORE_ARMED, VD_WRITE | VD_CREATE | VD_TRUNCATE);
  if (fd < 0)
    return fd;
  vd_close(fd);
  return vd_sync_dir(CORE_DATA);
}

bool core_link_ready(void) { return vd_size(CORE_READY) >= 0; }

bool core_link_take_ring(void) { return vd_size(CORE_RUNG) >= 0 && vd_remove(CORE_RUNG) >= 0; }
