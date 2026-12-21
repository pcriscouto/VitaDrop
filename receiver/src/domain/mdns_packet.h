#ifndef VITADROP_MDNS_PACKET_H
#define VITADROP_MDNS_PACKET_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* DNS-SD records for one VitaDrop receiver: "_vitadrop._tcp.local". The
 * iPhone finds the console by its certificate fingerprint in the TXT record,
 * so a new IP address never needs a new QR code. */
#define MDNS_SERVICE "_vitadrop._tcp.local"
#define MDNS_TXT_MAX 3

enum {
  MDNS_PTR = 1,
  MDNS_SRV = 2,
  MDNS_TXT = 4,
  MDNS_A = 8,
  MDNS_ENUMERATION = 16,
  MDNS_ALL = MDNS_PTR | MDNS_SRV | MDNS_TXT | MDNS_A
};

typedef struct {
  char instance[64]; /* "PS Vita (1A2B)" */
  char host[64];     /* "vitadrop-1a2b", without ".local" */
  uint16_t port;
  uint8_t ip[4];
  char txt[MDNS_TXT_MAX][80];
  int txt_count;
} MdnsService;

typedef struct {
  uint16_t id;
  int records;       /* MDNS_* bits that the questions ask for */
  bool unicast;      /* a question set the unicast-response bit */
  size_t questions_end;
  int question_count;
} MdnsQuery;

/* Fills the service from the receiver's fingerprint, port and dotted IPv4. */
int mdns_service_init(MdnsService *service, const char fingerprint[65],
                      uint16_t port, const char *ip);

/* Returns 1 when the packet is a query about this service, 0 when it is not,
 * and -1 when it is malformed. */
int mdns_parse_query(const uint8_t *packet, size_t length,
                     const MdnsService *service, MdnsQuery *query);

/* Builds a response with the requested records. A legacy (non-5353) query
 * gets its ID and questions echoed and short TTLs, as RFC 6762 asks. Returns
 * the length, or 0 when it does not fit. ttl 0 announces a goodbye. */
size_t mdns_build_response(const MdnsService *service, int records,
                           const uint8_t *query_packet, const MdnsQuery *query,
                           uint32_t ttl, uint8_t *out, size_t capacity);
#endif
