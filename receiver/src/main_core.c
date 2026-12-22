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

/* A plugin has no crt0: newlib is started by hand, with a heap sized for
 * SceShell's budget rather than the app's. */
int _newlib_heap_size_user = 1536 * 1024;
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
  _init_vita_heap();
  _init_vita_reent();
  _init_vita_malloc();
  _init_vita_io();
  /* No memory to spare: leave the shell alone instead of half starting. */
  void *probe = malloc(768 * 1024);
  if (!probe) {
    MARK("memoria insuficiente na tela inicial: nucleo desativado");
    return sceKernelExitThread(0);
  }
  free(probe);
  pthread_init();
  MARK("biblioteca C pronta");
  CoreConfig config = {.base = BASE, .bind_ip = "0.0.0.0", .fixed_ip = NULL,
                       .port = 53481, .mdns_port = 5353, .stop = &stop_requested,
                       .tick = tick, .log = log_line};
  /* Let the shell finish starting Wi-Fi and its own services first. */
  sceKernelDelayThread(5 * 1000 * 1000);
  core_supervise(&config);
  _free_vita_newlib();
  return sceKernelExitThread(0);
}

void _start() __attribute__((weak, alias("module_start")));
int module_start(SceSize args, void *argp) {
  (void)args;
  (void)argp;
  MARK("--- plugin carregado (1.31)");
  /* 176, below the default of 160: the shell comes first. 191 is the limit. */
  thread_id = sceKernelCreateThread("VitaDropCore", core_thread, 0x10000100 + 16,
                                    256 * 1024, 0, 0, NULL);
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
