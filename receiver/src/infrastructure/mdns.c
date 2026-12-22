#include "mdns.h"
#include "../domain/mdns_packet.h"
#include "../platform.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define GROUP_IP 0xfb0000e0u /* 224.0.0.251 in network byte order */
#define TTL 120
#define PACKET_MAX 1500

struct Mdns {
  pthread_t thread;
  pthread_mutex_t lock;
  bool stop, multicast;
  int socket;
  uint16_t service_port, mdns_port;
  char fingerprint[65], fixed_ip[16];
};

static bool current_ip(Mdns *m, char ip[16]) {
  if (*m->fixed_ip) {
    memcpy(ip, m->fixed_ip, 16);
    return true;
  }
  return vd_ip_address(ip) == 0 && *ip && strcmp(ip, "0.0.0.0");
}

static void announce(Mdns *m, const MdnsService *service, uint32_t ttl) {
  if (!m->multicast)
    return;
  uint8_t packet[PACKET_MAX];
  size_t n = mdns_build_response(service, MDNS_ALL, NULL, NULL, ttl, packet, sizeof packet);
  if (n)
    vd_udp_send(m->socket, packet, n, GROUP_IP, MDNS_PORT);
}

static bool stopping(Mdns *m) {
  pthread_mutex_lock(&m->lock);
  bool stop = m->stop;
  pthread_mutex_unlock(&m->lock);
  return stop;
}

static void *responder(void *arg) {
  Mdns *m = arg;
  MdnsService service;
  bool ready = false;
  char ip[16] = "";
  uint64_t next_check = 0, next_announce = 0;
  int announcements = 0;
  uint8_t packet[PACKET_MAX], reply[PACKET_MAX];
  while (!stopping(m)) {
    uint64_t now = vd_now_ms();
    if (now >= next_check) {
      next_check = now + 3000;
      char fresh[16];
      if (current_ip(m, fresh) && strcmp(fresh, ip)) {
        /* A new address: probe-free announce, three times as RFC 6762 suggests. */
        memcpy(ip, fresh, sizeof ip);
        ready = mdns_service_init(&service, m->fingerprint, m->service_port, ip) == 0;
        announcements = 0;
        next_announce = now;
      }
    }
    if (ready && announcements < 3 && now >= next_announce) {
      announce(m, &service, TTL);
      announcements++;
      next_announce = now + (1000u << announcements);
    }
    uint32_t from_ip = 0;
    uint16_t from_port = 0;
    int n = vd_udp_recv(m->socket, packet, sizeof packet, &from_ip, &from_port);
    if (n < 0) {
      vd_sleep_ms(200);
      continue;
    }
    if (!n || !ready)
      continue;
    MdnsQuery query;
    if (mdns_parse_query(packet, (size_t)n, &service, &query) != 1)
      continue;
    bool legacy = from_port != MDNS_PORT;
    size_t length = mdns_build_response(&service, query.records, legacy ? packet : NULL,
                                        legacy ? &query : NULL, TTL, reply, sizeof reply);
    if (!length)
      continue;
    if (legacy || query.unicast || !m->multicast)
      vd_udp_send(m->socket, reply, length, from_ip, from_port);
    else
      vd_udp_send(m->socket, reply, length, GROUP_IP, MDNS_PORT);
  }
  if (ready)
    announce(m, &service, 0); /* goodbye: browsers drop the console at once */
  return NULL;
}

Mdns *mdns_start(const char fingerprint[65], uint16_t service_port,
                 uint16_t mdns_port, const char *fixed_ip) {
  if (strlen(fingerprint) != 64)
    return NULL;
  Mdns *m = calloc(1, sizeof *m);
  if (!m)
    return NULL;
  m->multicast = mdns_port == MDNS_PORT;
  m->service_port = service_port;
  m->mdns_port = mdns_port;
  memcpy(m->fingerprint, fingerprint, 65);
  if (fixed_ip)
    strncpy(m->fixed_ip, fixed_ip, sizeof m->fixed_ip - 1);
  m->socket = vd_udp_open(mdns_port, m->multicast);
  if (m->socket < 0) {
    free(m);
    return NULL;
  }
  pthread_mutex_init(&m->lock, NULL);
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 32 * 1024);
  int r = pthread_create(&m->thread, &attr, responder, m);
  pthread_attr_destroy(&attr);
  if (r) {
    vd_socket_close(m->socket);
    pthread_mutex_destroy(&m->lock);
    free(m);
    return NULL;
  }
  return m;
}

void mdns_stop(Mdns *m) {
  if (!m)
    return;
  pthread_mutex_lock(&m->lock);
  m->stop = true;
  pthread_mutex_unlock(&m->lock);
  pthread_join(m->thread, NULL); /* the receive timeout bounds this to ~1 s */
  vd_socket_close(m->socket);
  pthread_mutex_destroy(&m->lock);
  free(m);
}
