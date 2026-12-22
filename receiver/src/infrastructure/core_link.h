#ifndef VITADROP_CORE_LINK_H
#define VITADROP_CORE_LINK_H
#include <stdbool.h>

/* The app and the doorbell plugin live in different processes and share only
 * these small files in the data folder:
 *
 *   core.armed  permission for one start of the plugin. A fault in the home
 *               screen stops the console from booting, so the plugin spends it
 *               before doing anything and earns it back after running well.
 *   core.retry  what a spent permission becomes: one more start. Switching the
 *               console off early is not a fault, but two in a row are.
 *   core.ready  the plugin is listening, in this boot of the console.
 *   core.rung   the plugin, not a person, is opening the app. */
#define CORE_DATA "ux0:data/VitaDrop"
#define CORE_ARMED CORE_DATA "/core.armed"
#define CORE_RETRY CORE_DATA "/core.retry"
#define CORE_READY CORE_DATA "/core.ready"
#define CORE_RUNG CORE_DATA "/core.rung"
#define CORE_LOG CORE_DATA "/core.log"

bool core_link_armed(void);
int core_link_arm(void);
bool core_link_ready(void);
/* True once after each ring. */
bool core_link_take_ring(void);
#endif
