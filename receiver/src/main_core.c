/* VitaDrop Core: the receiver as a user plugin loaded into SceShell by
 * taiHEN (under *main in ur0:tai/config.txt). It runs while the console is
 * awake, including during games, so the iPhone can send without anyone
 * opening the VitaDrop app. Pairing still happens in the app, where the X
 * press grants the trust this core relies on. */
#include "core_supervisor.h"
#include "platform.h"
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BASE "ux0:data/VitaDrop"
#define LOG BASE "/core.log"
#define LOG_LIMIT (64 * 1024)
#define ARMED BASE "/core.armed"
/* The shell starts with nothing of ours but this module: no heap, no network. */
#define SHELL_FIRST_US (40 * 1000 * 1000)
/* What must be left for the shell after the core took its share. */
#define SHELL_RESERVE (3 * 1024 * 1024)

/* A plugin has no crt0: newlib is started by hand, with a heap sized for
 * SceShell's budget rather than the app's. */
int _newlib_heap_size_user = 768 * 1024;
void _init_vita_heap(void);
void _init_vita_reent(void);
void _init_vita_malloc(void);
void _init_vita_io(void);
void _free_vita_io(void);
void _free_vita_malloc(void);
void _free_vita_reent(void);
void _free_vita_heap(void);
int pthread_init(void);
/* exit() in newlib reaches these, which crt0 provides for apps. Nothing in
 * the core calls exit, but the linker still needs them. */
void _fini(void) {}
void _free_vita_newlib(void) {
  _free_vita_io();
  _free_vita_malloc();
  _free_vita_reent();
  _free_vita_heap();
}

static volatile bool stop_requested;
static SceUID thread_id = -1;

static void log_line(const char *line) {
  int fd = sceIoOpen(LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
  if (fd < 0)
    return;
  SceIoStat st;
  if (sceIoGetstatByFd(fd, &st) >= 0 && st.st_size > LOG_LIMIT) {
    sceIoClose(fd);
    fd = sceIoOpen(LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0)
      return;
  }
  char text[200];
  int n = snprintf(text, sizeof text, "[%llu] %s\n", (unsigned long long)(vd_now_ms() / 1000), line);
  if (n > 0)
    sceIoWrite(fd, text, (SceSize)(n < (int)sizeof text ? n : (int)sizeof text - 1));
  sceIoClose(fd);
}

/* A transfer must not be cut by auto-suspend; idle time keeps the user's
 * power settings untouched. */
static void tick(bool busy) {
  if (busy)
    sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
}

/* Plain system calls only: works before the C library does, and tells a
 * plugin that was never loaded from one that stopped on the way. */
static void mark(const char *line, unsigned length) {
  sceIoMkdir("ux0:data", 0777);
  sceIoMkdir(BASE, 0777);
  int fd = sceIoOpen(LOG, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
  if (fd < 0)
    return;
  sceIoWrite(fd, line, length);
  sceIoClose(fd);
}
#define MARK(text) mark(text "\n", sizeof text)

/* Everything runs on this thread, never on the shell's: newlib keeps its state
 * in a thread-local slot that other plugins' copies of newlib use as well. */
static int core_thread(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  for (int waited = 0; waited < SHELL_FIRST_US; waited += 500 * 1000) {
    if (stop_requested)
      return sceKernelExitThread(0);
    sceKernelDelayThread(500 * 1000);
  }
  SceKernelFreeMemorySizeInfo memory = {.size = sizeof memory};
  int known = sceKernelGetFreeMemorySize(&memory);
  if (known >= 0 && memory.size_user < _newlib_heap_size_user + SHELL_RESERVE) {
    MARK("pouca memoria livre na tela inicial: nucleo desativado");
    return sceKernelExitThread(0);
  }
  _init_vita_heap();
  _init_vita_reent();
  _init_vita_malloc();
  _init_vita_io();
  /* No memory to spare: leave the shell alone instead of half starting. */
  void *probe = malloc(512 * 1024);
  if (!probe) {
    MARK("memoria insuficiente na tela inicial: nucleo desativado");
    return sceKernelExitThread(0);
  }
  free(probe);
  pthread_init();
  char line[96];
  int before = memory.size_user;
  if (known >= 0 && sceKernelGetFreeMemorySize(&memory) >= 0)
    snprintf(line, sizeof line, "memoria livre: %d KB antes, %d KB depois", before / 1024, memory.size_user / 1024);
  else
    snprintf(line, sizeof line, "memoria livre desconhecida: %08X", (unsigned)known);
  log_line(line);
  CoreConfig config = {.base = BASE, .bind_ip = "0.0.0.0", .fixed_ip = NULL,
                       .port = 53481, .mdns_port = 5353, .steady_ms = 90 * 1000, .stop = &stop_requested,
                       .tick = tick, .log = log_line};
  core_supervise(&config);
  _free_vita_newlib();
  return sceKernelExitThread(0);
}

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  /* Spend the permission before anything else. Without it, or without a card
   * to record it on, do nothing: the console must always reach its home. */
  if (sceIoRemove(ARMED) < 0) {
    MARK("--- plugin sem permissao de partida: nada feito (libere no app com o triangulo)");
    return SCE_KERNEL_START_NO_RESIDENT;
  }
  SceIoStat st;
  if (sceIoSync("ux0:", 0) < 0 || sceIoGetstat(ARMED, &st) >= 0)
    return SCE_KERNEL_START_NO_RESIDENT;
  MARK("--- plugin carregado (1.32)");
  /* 176, below the default of 160: the shell comes first. 191 is the limit. */
  thread_id = sceKernelCreateThread("VitaDropCore", core_thread, 0x10000100 + 16,
                                    96 * 1024, 0, 0, NULL);
  if (thread_id < 0 || sceKernelStartThread(thread_id, 0, NULL) < 0) {
    MARK("falha ao criar a thread do nucleo");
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
