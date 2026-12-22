#include "core_supervisor.h"
#include "infrastructure/core_link.h"
#include "infrastructure/mdns.h"
#include "server.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>

typedef struct {
  Server *server;
  Mdns *mdns;
  pthread_t thread;
  bool running;
  char ip[16];
} Live;

static void *serve(void *arg) {
  server_run(arg);
  return NULL;
}

/* Repeated failures are logged once, not at every retry. */
static void say(const CoreConfig *c, const char *line) {
  static char last[160];
  if (!c->log || !strcmp(last, line))
    return;
  snprintf(last, sizeof last, "%s", line);
  c->log(line);
}

static void shut(Live *l) {
  if (l->server) {
    server_stop(l->server);
    if (l->running)
      pthread_join(l->thread, NULL);
    server_destroy(l->server);
  }
  mdns_stop(l->mdns);
  memset(l, 0, sizeof *l);
}

static bool address(const CoreConfig *c, char ip[16]) {
  if (c->fixed_ip) {
    snprintf(ip, 16, "%s", c->fixed_ip);
    return true;
  }
  int r = vd_network_init();
  if (r < 0) {
    char line[160];
    snprintf(line, sizeof line, "aguardando a rede do sistema: %s %08X", vd_last_operation(), (unsigned)r);
    say(c, line);
    return false;
  }
  return vd_ip_address(ip) == 0 && *ip && strcmp(ip, "0.0.0.0");
}

/* Nothing to serve before the app has paired an iPhone. */
static bool paired(const CoreConfig *c) {
  char path[VD_PATH_MAX];
  snprintf(path, sizeof path, "%s/client.tokens", c->base);
  return vd_size(path) >= 65;
}

static void boot(const CoreConfig *c, Live *l, const char *ip) {
  /* One line before each step: the last one names the step that failed. */
  say(c, "abrindo o servidor");
  StartupDiagnostic d;
  ServerOptions o = {.base = c->base, .bind_ip = c->bind_ip, .display_ip = ip,
                     .port = c->port, .headless = true};
  l->server = server_create(&o, &d);
  if (!l->server) {
    char line[160];
    snprintf(line, sizeof line, "falha ao iniciar: %s %s %08X %08X", d.stage, d.operation,
             (unsigned)d.code, (unsigned)d.platform_code);
    say(c, line);
    return;
  }
  say(c, "criando a thread do receptor");
  pthread_attr_t attr;
  pthread_attr_init(&attr);
  pthread_attr_setstacksize(&attr, 128 * 1024);
  l->running = pthread_create(&l->thread, &attr, serve, l->server) == 0;
  pthread_attr_destroy(&attr);
  if (!l->running) {
    say(c, "falha ao criar a thread do receptor");
    shut(l);
    return;
  }
  snprintf(l->ip, sizeof l->ip, "%s", ip);
  Snapshot view;
  server_snapshot(l->server, &view);
  say(c, "anunciando na rede");
  l->mdns = mdns_start(view.fingerprint, view.port, c->mdns_port, c->fixed_ip);
  char line[160];
  snprintf(line, sizeof line, "servindo em %s:%u%s", ip, (unsigned)view.port,
           l->mdns ? " com Bonjour" : " sem Bonjour");
  say(c, line);
}

void core_supervise(const CoreConfig *c) {
  Live live = {0};
  CoreLinkWatch watch = {0};
  bool yielded = false;
  uint64_t next_attempt = 0, next_report = 0, next_mdns = 0;
  unsigned failures = 0;
  bool armed = core_link_armed(c->base);
  uint64_t steady_from = vd_now_ms();
  core_link_mark_installed(c->base);
  core_link_report_busy(c->base, false);
  core_link_set_yielded(c->base, false);
  say(c, "nucleo iniciado");
  while (!*c->stop) {
    uint64_t now = vd_now_ms();
    if (!armed && now - steady_from >= c->steady_ms) {
      armed = core_link_arm(c->base, true) == 0;
      steady_from = now;
      if (armed) say(c, "funcionando bem: proxima partida liberada");
    }
    if (core_link_app_active(c->base, &watch, now)) {
      if (live.server) {
        if (server_stop_if_idle(live.server)) {
          shut(&live);
          say(c, "app aberto: porta cedida");
        } else if (now >= next_report) {
          next_report = now + 1000;
          core_link_report_busy(c->base, true);
        }
      }
      if (!live.server && !yielded) {
        /* Yielded first: the app never sees a gap between the two files. */
        core_link_set_yielded(c->base, true);
        core_link_report_busy(c->base, false);
        yielded = true;
      }
    } else {
      if (yielded) {
        core_link_set_yielded(c->base, false);
        yielded = false;
        next_attempt = 0;
        say(c, "app fechado: retomando");
      }
      char ip[16];
      if (now < next_attempt) {
        /* wait */
      } else if (live.server) {
        /* A new address needs new sockets. So does Wi-Fi that went away and
         * came back with the same one: sleep kills the old sockets. */
        next_attempt = now + 2000;
        bool online = address(c, ip);
        if ((!online || strcmp(ip, live.ip) || server_listener_lost(live.server)) &&
            server_stop_if_idle(live.server)) {
          shut(&live);
          say(c, online ? "rede mudou: reiniciando" : "sem Wi-Fi: aguardando");
          next_attempt = 0;
        } else if (!live.mdns && now >= next_mdns) {
          next_mdns = now + 30000;
          Snapshot view;
          server_snapshot(live.server, &view);
          live.mdns = mdns_start(view.fingerprint, view.port, c->mdns_port, c->fixed_ip);
        }
      } else if (!paired(c)) {
        next_attempt = now + 5000;
        say(c, "sem iPhone pareado: abra o app para parear");
      } else if (address(c, ip)) {
        /* Opening the network is a risk of its own, whenever it happens. */
        if (armed && core_link_arm(c->base, false) < 0) {
          say(c, "sem como gravar no cartao: nao vou arriscar");
          next_attempt = now + 30000;
          vd_sleep_ms(500);
          continue;
        }
        armed = false;
        boot(c, &live, ip);
        steady_from = vd_now_ms();
        /* 3, 6, 12, 24, then every 48 seconds. */
        failures = live.server ? 0 : failures + 1;
        next_attempt = now + 3000 * (1u << (failures > 4 ? 4 : failures ? failures - 1 : 0));
      } else
        next_attempt = now + 3000;
    }
    if (c->tick)
      c->tick(live.server && !server_idle(live.server));
    vd_sleep_ms(500);
  }
  shut(&live);
  core_link_set_yielded(c->base, false);
  say(c, "nucleo encerrado");
}
