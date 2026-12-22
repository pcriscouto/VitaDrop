#ifndef VITADROP_INSTALLER_H
#define VITADROP_INSTALLER_H
#include "../storage.h"
#include "vpk.h"

/* Is there an app with this title on the console already? */
bool installer_present(Storage *storage, const char *title_id);
/* Extracts and hands the folder to the console's own installer, which creates
 * the bubble. Leaves nothing behind but the installed app. The code of a
 * refusal goes to *system. */
VpkResult installer_run(Storage *storage, const char *vpk, const VpkInfo *info,
                        VpkProgress progress, void *context, int *system);
/* Removes what an interrupted installation left. */
void installer_clean(Storage *storage);
#endif
