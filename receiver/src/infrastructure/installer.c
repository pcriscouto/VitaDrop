#include "installer.h"
#include "trash.h"
#include <stdio.h>
#include <string.h>

static bool app_path(Storage *s, const char *title_id, char out[VD_PATH_MAX]) {
#ifdef __vita__
  (void)s;
  int n = snprintf(out, VD_PATH_MAX, "ux0:app/%s", title_id);
#else
  int n = snprintf(out, VD_PATH_MAX, "%s/explorer/ux0/app/%s", s->base, title_id);
#endif
  return n > 0 && n < VD_PATH_MAX;
}

#ifdef __vita__
#include <psp2/promoterutil.h>
#include <psp2/sysmodule.h>

static int promote(Storage *s, const char *folder, const char *title_id) {
  (void)s;
  (void)title_id;
  /* The installer's library needs the system's interface library first. */
  static uint32_t setup[] = {0x180000, (uint32_t)-1, (uint32_t)-1, 1, (uint32_t)-1, (uint32_t)-1};
  int inner = -1;
  SceSysmoduleOpt option = {.flags = sizeof option, .result = &inner, .unused = {-1, -1}};
  bool paf = sceSysmoduleLoadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, sizeof setup, setup, &option) >= 0;
  int r = sceSysmoduleLoadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
  if (r >= 0) {
    if ((r = scePromoterUtilityInit()) >= 0) {
      r = scePromoterUtilityPromotePkgWithRif(folder, 1);
      scePromoterUtilityExit();
    }
    sceSysmoduleUnloadModuleInternal(SCE_SYSMODULE_INTERNAL_PROMOTER_UTIL);
  }
  if (paf) {
    SceSysmoduleOpt none = {0};
    sceSysmoduleUnloadModuleInternalWithArg(SCE_SYSMODULE_INTERNAL_PAF, 0, NULL, &none);
  }
  return r;
}
#else
/* Stands for the console's installer: the folder becomes the app. */
static int promote(Storage *s, const char *folder, const char *title_id) {
  char app[VD_PATH_MAX], parent[VD_PATH_MAX], head[VD_PATH_MAX];
  if (!app_path(s, title_id, app))
    return -1;
  snprintf(parent, sizeof parent, "%s", app);
  *strrchr(parent, '/') = 0;
  snprintf(head, sizeof head, "%.480s/sce_sys/package/head.bin", folder);
  if (vd_file_type(head) != 2)
    return -2;
  vd_mkdir(parent);
  if (trash_delete_tree(app) < 0)
    return -3;
  return vd_rename_new(folder, app);
}
#endif

bool installer_present(Storage *s, const char *title_id) {
  char app[VD_PATH_MAX];
  return app_path(s, title_id, app) && vd_file_type(app) == 1;
}

static bool work_folder(Storage *s, char out[VD_PATH_MAX]) {
  int n = snprintf(out, VD_PATH_MAX, "%s/install", s->base);
  return n > 0 && n < VD_PATH_MAX;
}

void installer_clean(Storage *s) {
  char folder[VD_PATH_MAX];
  if (work_folder(s, folder))
    trash_delete_tree(folder);
}

VpkResult installer_run(Storage *s, const char *vpk, const VpkInfo *info,
                        VpkProgress progress, void *context, int *system) {
  char folder[VD_PATH_MAX];
  *system = 0;
  if (!work_folder(s, folder) || trash_delete_tree(folder) < 0)
    return VPK_IO;
  VpkResult result = vpk_extract(vpk, folder, info, progress, context);
  if (result == VPK_OK && (*system = promote(s, folder, info->title_id)) < 0)
    result = VPK_REFUSED;
  trash_delete_tree(folder);
  return result;
}
