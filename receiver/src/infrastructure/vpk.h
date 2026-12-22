#ifndef VITADROP_VPK_H
#define VITADROP_VPK_H
#include <stdbool.h>
#include <stdint.h>

/* A VPK is a ZIP with sce_sys/param.sfo and eboot.bin. It comes from anywhere,
 * so everything is checked before a single file is written: names cannot leave
 * the folder, sizes cannot lie, and the title cannot be one of the system's or
 * a store game's. */
typedef enum {
  VPK_OK = 0,
  VPK_DAMAGED = -1,     /* not a ZIP, truncated, or a checksum does not match */
  VPK_UNSUPPORTED = -2, /* encrypted, ZIP64 or an unknown compression */
  VPK_UNSAFE_NAME = -3, /* a path that would leave the folder */
  VPK_NOT_AN_APP = -4,  /* no param.sfo or no eboot.bin */
  VPK_PROTECTED = -5,   /* system, store or VitaDrop's own title */
  VPK_NO_SPACE = -6,
  VPK_IO = -7,
  VPK_REFUSED = -8      /* the console's installer said no */
} VpkResult;

typedef struct {
  char title[128], title_id[10], content_id[48];
  uint64_t bytes;
  unsigned files;
  /* Some module inside asks for more than the ordinary homebrew sandbox. */
  bool full_access;
} VpkInfo;

typedef void (*VpkProgress)(void *context, uint64_t done, uint64_t total);

VpkResult vpk_inspect(const char *path, VpkInfo *info);
/* Into a folder that must not exist yet. On failure, what was written stays
 * for the caller to remove. */
VpkResult vpk_extract(const char *path, const char *folder, const VpkInfo *info,
                      VpkProgress progress, void *context);
#endif
