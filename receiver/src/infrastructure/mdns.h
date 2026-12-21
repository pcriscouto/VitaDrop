#ifndef VITADROP_MDNS_H
#define VITADROP_MDNS_H
#include <stdbool.h>
#include <stdint.h>

#define MDNS_PORT 5353

typedef struct Mdns Mdns;

/* Advertises the receiver over Bonjour until mdns_stop. On port 5353 it joins
 * the multicast group and announces itself; on any other port (tests) it only
 * answers unicast queries on loopback. fixed_ip, when given, replaces the
 * console's Wi-Fi address. Returns NULL when the socket cannot be opened. */
Mdns *mdns_start(const char fingerprint[65], uint16_t service_port,
                 uint16_t mdns_port, const char *fixed_ip);
void mdns_stop(Mdns *mdns);
#endif
