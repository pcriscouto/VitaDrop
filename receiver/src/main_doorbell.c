/* VitaDrop Core: a doorbell in the console's home screen, loaded into SceShell
 * by taiHEN (under *main in config.txt). The trusted iPhone rings; the plugin
 * opens the VitaDrop app, which receives with its own memory.
 *
 * SceShell has about 50 MB for everything it does and keeps very little of it
 * free. Up to 1.32 this plugin was the whole receiver, over 1 MB of it, and the
 * console failed to boot. Hence the rules here: no heap, no C library state,
 * one small thread, system calls only. */
#include "domain/doorbell.h"
#include "infrastructure/core_link.h"
#include <psp2/appmgr.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <string.h>

#define SECOND (1000 * 1000)
#define SHELL_FIRST 20 /* seconds the shell gets to itself */
#define STEADY_MS (30 * 1000)
#define LOG_LIMIT (32 * 1024)
#define APP "VDROP0001"

static volatile bool stop_requested;
static SceUID thread_id = -1;

static uint64_t now_ms(void) { return (uint64_t)sceKernelGetSystemTimeWide() / 1000; }

static int touch(const char *path) {
  int fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
  return fd < 0 ? fd : sceIoClose(fd);
}

static void say(const char *line, int code) {
  char text[160];
  int n = sceClibSnprintf(text, sizeof text, code ? "[%u] %s %08X\n" : "[%u] %s\n",
                          (unsigned)(now_ms() / 1000), line, (unsigned)code);
  SceIoStat st;
  int flags = SCE_O_WRONLY | SCE_O_CREAT |
              (sceIoGetstat(CORE_LOG, &st) >= 0 && st.st_size > LOG_LIMIT ? SCE_O_TRUNC : SCE_O_APPEND);
  int fd = sceIoOpen(CORE_LOG, flags, 0666);
  if (fd < 0)
    return;
  sceIoWrite(fd, text, (SceSize)(n < (int)sizeof text ? n : (int)sizeof text - 1));
  sceIoClose(fd);
}

/* Imports are weak: until SceShell loads SceNet its functions do not exist. */
static bool shell_has_net(void) {
  static SceUID ids[256];
  static SceKernelModuleInfo info;
  SceSize count = sizeof ids / sizeof *ids;
  if (sceKernelGetModuleList(0xFF, ids, &count) < 0)
    return false;
  for (SceSize i = 0; i < count && i < sizeof ids / sizeof *ids; i++) {
    sceClibMemset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceKernelGetModuleInfo(ids[i], &info) >= 0 &&
        !sceClibStrncmp(info.module_name, "SceLibNetCtl", sizeof info.module_name))
      return true;
  }
  return false;
}

static int listen_udp(void) {
  int s = sceNetSocket("VitaDropBell", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, 0);
  if (s < 0)
    return s;
  int yes = 1, wait = SECOND;
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &yes, sizeof yes);
  SceNetSockaddrIn at = {.sin_len = sizeof at, .sin_family = SCE_NET_AF_INET,
                         .sin_port = __builtin_bswap16(DOORBELL_PORT)};
  /* Without the timeout this thread could never be stopped. */
  int r = sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &wait, sizeof wait);
  if (r >= 0)
    r = sceNetBind(s, (SceNetSockaddr *)&at, sizeof at);
  if (r < 0) {
    sceNetSocketClose(s);
    return r;
  }
  return s;
}

/* The digest the app writes when X grants trust, and removes on revocation. */
static bool read_key(char key[DOORBELL_KEY]) {
  int fd = sceIoOpen(CORE_DATA "/trust.state", SCE_O_RDONLY, 0);
  if (fd < 0)
    return false;
  int n = sceIoRead(fd, key, DOORBELL_KEY);
  sceIoClose(fd);
  return n == DOORBELL_KEY;
}

/* Opening VitaDrop would make the system close whatever is running. */
static bool other_app_open(void) {
  SceInt32 ids[8];
  int count = sceAppMgrGetRunningAppIdListForShell(ids, 8);
  if (count < 0) {
    say("lista de apps abertos indisponivel", count);
    return true;
  }
  for (int i = 0; i < count && i < 8; i++) {
    char name[64] = {0};
    SceUID pid = sceAppMgrGetProcessIdByAppIdForShell(ids[i]);
    if (pid < 0 || sceAppMgrGetNameById(pid, name) < 0)
      name[0] = 0;
    if (sceClibStrncmp(name, APP, sizeof APP)) {
      char line[120];
      sceClibSnprintf(line, sizeof line, "toque valido, mas ha outro app aberto: %s (%d de %d)",
                      name[0] ? name : "sem nome", i + 1, count);
      say(line, 0);
      return true;
    }
  }
  return false;
}

static void serve(int s, Doorbell *bell) {
  uint8_t in[DOORBELL_PACKET], out[DOORBELL_PACKET], random[16];
  char key[DOORBELL_KEY];
  SceNetSockaddrIn from;
  unsigned int length = sizeof from;
  int n = sceNetRecvfrom(s, in, sizeof in, 0, (SceNetSockaddr *)&from, &length);
  if (n < 0)
    return;
  bool known = doorbell_is_ring(in, n) && read_key(key);
  if (sceKernelGetRandomNumber(random, sizeof random) < 0)
    return;
  int reply = 0;
  char answer;
  if (!doorbell_receive(bell, in, n, now_ms(), known ? key : NULL, random, out, &reply)) {
    static uint64_t next_note;
    if (!reply && doorbell_is_ring(in, n) && now_ms() >= next_note) {
      next_note = now_ms() + 30 * 1000;
      say(known ? "toque recusado: nao e o iPhone autorizado" : "toque recusado: nenhum iPhone autorizado", 0);
    }
    if (reply)
      sceNetSendto(s, out, (unsigned)reply, 0, (SceNetSockaddr *)&from, length);
    return;
  }
  bool open = doorbell_should_open(bell, now_ms(), other_app_open(), &answer);
  if (open) {
    say("o iPhone tocou: abrindo o VitaDrop", 0);
    touch(CORE_RUNG);
    int r = sceAppMgrLaunchAppByUri(0x20000, "psgm:play?titleid=" APP);
    if (r < 0) {
      say("o sistema nao abriu o VitaDrop", r);
      sceIoRemove(CORE_RUNG);
      answer = DOORBELL_FAILED;
    }
  }
  sceNetSendto(s, out, (unsigned)doorbell_answer(answer, out), 0, (SceNetSockaddr *)&from, length);
}

static bool pause_for(int seconds) {
  for (int i = 0; i < seconds * 2; i++) {
    if (stop_requested)
      return false;
    sceKernelDelayThread(SECOND / 2);
  }
  return true;
}

static int bell_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  static Doorbell bell;
  if (!pause_for(SHELL_FIRST))
    return sceKernelExitThread(0);
  while (!shell_has_net())
    if (!pause_for(3))
      return sceKernelExitThread(0);
  say("abrindo a campainha", 0);
  int s = -1, last_error = 0;
  bool ready = false, armed = false;
  uint64_t ready_at = 0, reopen_at = 0;
  while (!stop_requested) {
    if (s < 0) {
      s = listen_udp();
      if (s < 0) {
        if (s != last_error)
          say("a rede recusou a campainha", s);
        last_error = s;
        pause_for(3);
        continue;
      }
      last_error = 0;
      reopen_at = now_ms() + 60 * 1000;
      if (!ready) {
        ready = true;
        ready_at = now_ms();
        touch(CORE_READY);
        say("campainha pronta", 0);
      }
    }
    if (ready && !armed && now_ms() - ready_at >= STEADY_MS) {
      armed = true;
      int r = touch(CORE_ARMED);
      sceIoRemove(CORE_RETRY);
      if (r >= 0)
        r = sceIoSync("ux0:", 0);
      say(r < 0 ? "sem como gravar no cartao" : "funcionando bem: proxima partida liberada", r < 0 ? r : 0);
    }
    uint64_t before = now_ms();
    serve(s, &bell);
    /* Sleep kills sockets, not always with an error: renew it now and then. */
    if (now_ms() >= reopen_at) {
      sceNetSocketClose(s);
      s = -1;
    } else if (now_ms() - before < 5)
      sceKernelDelayThread(20 * 1000); /* a dead socket or a flood: do not spin */
  }
  if (s >= 0)
    sceNetSocketClose(s);
  sceIoRemove(CORE_READY);
  return sceKernelExitThread(0);
}

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(CORE_DATA, 0777);
  sceIoRemove(CORE_READY); /* left by the previous boot */
  /* Spend the permission before anything else. Without it, or without a card
   * to record it on, do nothing: the console must always reach its home. */
  SceIoStat st;
  bool full = sceIoGetstat(CORE_ARMED, &st) >= 0;
  if (full) {
    sceIoRemove(CORE_RETRY);
    if (sceIoRename(CORE_ARMED, CORE_RETRY) < 0)
      return SCE_KERNEL_START_NO_RESIDENT;
  } else if (sceIoRemove(CORE_RETRY) < 0) {
    say("--- campainha sem permissao: nada feito (libere no app com o triangulo)", 0);
    return SCE_KERNEL_START_NO_RESIDENT;
  }
  if (sceIoSync("ux0:", 0) < 0 || sceIoGetstat(full ? CORE_ARMED : CORE_RETRY, &st) >= 0)
    return SCE_KERNEL_START_NO_RESIDENT;
  say(full ? "--- campainha carregada (1.34)" : "--- campainha carregada (1.34), ultima tentativa", 0);
  /* 176, below the default of 160: the shell comes first. 191 is the limit. */
  thread_id = sceKernelCreateThread("VitaDropBell", bell_thread, 0x10000100 + 16, 32 * 1024, 0, 0, NULL);
  int r = thread_id < 0 ? thread_id : sceKernelStartThread(thread_id, 0, NULL);
  if (r < 0) {
    say("falha ao criar a thread", r);
    return SCE_KERNEL_START_NO_RESIDENT;
  }
  return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  stop_requested = true;
  if (thread_id >= 0) {
    sceKernelWaitThreadEnd(thread_id, NULL, NULL);
    sceKernelDeleteThread(thread_id);
  }
  return SCE_KERNEL_STOP_SUCCESS;
}
