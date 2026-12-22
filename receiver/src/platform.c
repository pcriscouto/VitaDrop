#include "platform.h"
#include <errno.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static _Atomic int platform_error;
static _Atomic(const char *) platform_operation;
void vd_error_reset(void) {
  atomic_store(&platform_error, 0);
  atomic_store(&platform_operation, NULL);
}
int vd_last_error(void) { return atomic_load(&platform_error); }
const char *vd_last_operation(void) {
  const char *op = atomic_load(&platform_operation);
  return op ? op : "-";
}
static int tracked(const char *op, int value) {
  if (value < 0) {
    atomic_store(&platform_operation, op);
    atomic_store(&platform_error, value);
  }
  return value;
}
#ifdef __vita__
#include <psp2/appmgr.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/net/netctl.h>
#include <psp2/sysmodule.h>
#ifndef VD_NET_SHARED
static unsigned char net_memory[1024 * 1024] __attribute__((aligned(64)));
#endif
#ifdef VD_NET_SHARED
#include <psp2/kernel/modulemgr.h>
/* SceNet imports are weak in the core: until SceShell loads the library, the
 * functions do not exist and must not be called. */
static bool shell_has_net(void) {
  static SceUID ids[256];
  SceSize count = sizeof ids / sizeof *ids;
  if (sceKernelGetModuleList(0xFF, ids, &count) < 0)
    return false;
  for (SceSize i = 0; i < count && i < sizeof ids / sizeof *ids; i++) {
    static SceKernelModuleInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceKernelGetModuleInfo(ids[i], &info) >= 0 && !strcmp(info.module_name, "SceLibNetCtl"))
      return true;
  }
  return false;
}
#endif
struct VDDirectory { int fd; };
VDDirectory *vd_directory_open(const char *path) {
  int fd = sceIoDopen(path);
  if (fd < 0)
    return NULL;
  VDDirectory *dir = malloc(sizeof *dir);
  if (!dir) { sceIoDclose(fd); return NULL; }
  dir->fd = fd;
  return dir;
}
int vd_directory_next(VDDirectory *dir, VDDirEntry *entry) {
  SceIoDirent e = {0};
  int result = sceIoDread(dir->fd, &e);
  if (result <= 0) return result;
  snprintf(entry->name, sizeof entry->name, "%s", e.d_name);
  entry->directory = SCE_S_ISDIR(e.d_stat.st_mode);
  entry->size = e.d_stat.st_size;
  return 1;
}
void vd_directory_close(VDDirectory *dir) {
  sceIoDclose(dir->fd);
  free(dir);
}
int vd_file_type(const char *p) {
  SceIoStat st;
  if (sceIoGetstat(p, &st) < 0) return 0;
  return SCE_S_ISDIR(st.st_mode) ? 1 : SCE_S_ISREG(st.st_mode) ? 2 : -1;
}
int vd_mtime(const char *p, uint64_t *stamp) {
  SceIoStat st;
  if (sceIoGetstat(p, &st) < 0) return -1;
  const SceDateTime *t = &st.st_mtime;
  *stamp = ((((((uint64_t)t->year * 13 + t->month) * 32 + t->day) * 24 + t->hour) * 60 +
             t->minute) * 60 + t->second) * 1000000ull + t->microsecond;
  return 0;
}
int vd_open(const char *p, int f) {
  int m = (f & VD_WRITE) ? ((f & VD_READ) ? SCE_O_RDWR : SCE_O_WRONLY)
                         : SCE_O_RDONLY;
  if (f & VD_CREATE)
    m |= SCE_O_CREAT;
  if (f & VD_EXCLUSIVE)
    m |= SCE_O_EXCL;
  if (f & VD_TRUNCATE)
    m |= SCE_O_TRUNC;
  return tracked("sceIoOpen", sceIoOpen(p, m, 0600));
}
int vd_read(int fd, void *p, size_t n) {
  return tracked("sceIoRead", sceIoRead(fd, p, n));
}
int vd_write(int fd, const void *p, size_t n) {
  return tracked("sceIoWrite", sceIoWrite(fd, p, n));
}
int vd_close(int fd) { return tracked("sceIoClose", sceIoClose(fd)); }
int vd_seek(int fd, uint64_t n) {
  return sceIoLseek(fd, (SceOff)n, SCE_SEEK_SET) == (SceOff)n ? 0 : -1;
}
int vd_truncate(int fd, uint64_t n) {
  SceIoStat state = {0};
  state.st_size = (SceOff)n;
  return sceIoChstatByFd(fd, &state, SCE_CST_SIZE);
}
int vd_sync(int fd) { return tracked("sceIoSyncByFd", sceIoSyncByFd(fd, 0)); }
int vd_sync_dir(const char *p) {
  char volume[8] = "ux0:";
  const char *colon = strchr(p, ':');
  if (colon && colon-p < 7) { size_t n = (size_t)(colon-p+1); memcpy(volume,p,n); volume[n]=0; }
  return tracked("sceIoSync", sceIoSync(volume, 0));
}
int64_t vd_size(const char *p) {
  SceIoStat s;
  return sceIoGetstat(p, &s) < 0 ? -1 : s.st_size;
}
int vd_mkdir(const char *p) {
  int result = sceIoMkdir(p, 0700);
  if (result >= 0)
    return 0;
  SceIoStat s;
  if (sceIoGetstat(p, &s) >= 0 && SCE_S_ISDIR(s.st_mode))
    return 0;
  return tracked("sceIoMkdir", result);
}
int vd_remove(const char *p) { return sceIoRemove(p); }
int vd_rmdir(const char *p) { return sceIoRmdir(p); }
int vd_move_new(const char *a, const char *b) {
  if (vd_size(b) >= 0)
    return -1;
  return tracked("sceIoRename", sceIoRename(a, b));
}
int vd_rename_new(const char *a, const char *b) { return vd_move_new(a, b); }
int vd_free_space(const char *p, uint64_t *bytes) {
  char volume[8] = "ux0:";
  const char *colon = strchr(p, ':');
  if (colon && colon-p < 7) { size_t n = (size_t)(colon-p+1); memcpy(volume,p,n); volume[n]=0; }
  uint64_t capacity = 0, available = 0;
  int result = sceAppMgrGetDevInfo(volume, &capacity, &available);
  if (result >= 0 && capacity > 0 && available <= capacity) {
    *bytes = available;
    return 0;
  }
  SceIoDevInfo i = {0};
  result = sceIoDevctl(volume, 0x3001, NULL, 0, &i, sizeof i);
  if (result < 0 || i.max_size <= 0 || i.free_size < 0 || i.free_size > i.max_size)
    return tracked("sceIoDevctl espaco", result < 0 ? result : -1);
  *bytes = (uint64_t)i.free_size;
  return 0;
}
int vd_random(void *p, size_t n) {
  // The Vita kernel RNG accepts at most 64 bytes per syscall. Mbed TLS
  // entropy sources can request a larger buffer (128 bytes by default).
  unsigned char *out = p;
  while (n) {
    size_t count = n > 64 ? 64 : n;
    int result = tracked("sceKernelGetRandomNumber",
                         sceKernelGetRandomNumber(out, count));
    if (result < 0)
      return result;
    out += count;
    n -= count;
  }
  return 0;
}
uint64_t vd_now_ms(void) { return sceKernelGetProcessTimeWide() / 1000; }
void vd_sleep_ms(unsigned ms) { sceKernelDelayThread(ms * 1000); }
int vd_network_init(void) {
  static bool initialized = false;
  if (initialized)
    return 0;
#ifdef VD_NET_SHARED
  /* Inside SceShell the network belongs to the system. Starting it here, with
   * our memory, could leave the console without Wi-Fi: only wait for it. */
  if (!shell_has_net())
    return tracked("biblioteca de rede ainda nao carregada", -1);
  int state = 0, status = sceNetCtlInetGetState(&state);
  if (status < 0)
    return tracked("SceNetCtl do sistema", status);
  if (state != SCE_NETCTL_STATE_CONNECTED)
    return tracked("Wi-Fi ainda nao conectado", -1);
  int probe = sceNetSocket("VitaDropProbe", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
  if (probe < 0)
    return tracked("SceNet do sistema", probe);
  sceNetSocketClose(probe);
  initialized = true;
  return 0;
#else
  sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
  SceNetInitParam param = {net_memory, sizeof net_memory, 0};
  int ret = sceNetInit(&param);
  if (ret < 0) {
    // Another subsystem may have initialized SceNet already. Confirm it is
    // usable before proceeding.
    int probe =
        sceNetSocket("VitaDropProbe", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (probe < 0)
      return tracked("sceNetInit", ret);
    sceNetSocketClose(probe);
  }
  ret = sceNetCtlInit();
  if (ret < 0) {
    int state;
    if (sceNetCtlInetGetState(&state) < 0)
      return tracked("sceNetCtlInit", ret);
  }
  initialized = true;
  return 0;
#endif
}
int vd_ip_address(char out[16]) {
  SceNetCtlInfo i;
  int ret = sceNetCtlInetGetInfo(SCE_NETCTL_INFO_GET_IP_ADDRESS, &i);
  if (ret < 0)
    return tracked("sceNetCtlInetGetInfo", ret);
  snprintf(out, 16, "%s", i.ip_address);
  return 0;
}
int vd_listen(const char *ip, uint16_t port, uint16_t *bound_port) {
  // Retail firmware can reject a particular address/port combination even with
  // a usable network. Retry ordinary socket configurations only, without
  // changing application privileges.
  static const struct {
    int protocol;
    bool own_ip, reuse, zero_length;
  } variants[] = {
      {SCE_NET_IPPROTO_TCP, true, false, false},
      {SCE_NET_IPPROTO_TCP, false, false, false},
      {0, true, false, false},
      {0, false, false, false},
      {SCE_NET_IPPROTO_TCP, false, true, false},
      {SCE_NET_IPPROTO_TCP, true, false, true},
      {SCE_NET_IPPROTO_TCP, false, false, true},
  };
  const uint16_t ports[] = {port, 8088, 0};
  int last = SCE_NET_ERROR_EACCES;
  for (size_t p = 0; p < sizeof ports / sizeof ports[0]; p++) {
    for (size_t v = 0; v < sizeof variants / sizeof variants[0]; v++) {
      int s = sceNetSocket("VitaDrop", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM,
                           variants[v].protocol);
      if (s < 0) {
        last = tracked("sceNetSocket", s);
        continue;
      }
      if (variants[v].reuse) {
        int one = 1;
        sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one,
                         sizeof one);
      }
      SceNetSockaddrIn a = {0};
      a.sin_len = variants[v].zero_length ? 0 : sizeof a;
      a.sin_family = SCE_NET_AF_INET;
      a.sin_port = sceNetHtons(ports[p]);
      a.sin_addr.s_addr = SCE_NET_INADDR_ANY;
      if (variants[v].own_ip) {
        int converted = sceNetInetPton(SCE_NET_AF_INET, ip, &a.sin_addr);
        if (converted < 0 || a.sin_addr.s_addr == 0) {
          sceNetSocketClose(s);
          continue;
        }
      }
      int result = sceNetBind(s, (SceNetSockaddr *)&a, sizeof a);
      if (result < 0) {
        last = tracked(p == 2 ? "sceNetBind porta auto" : "sceNetBind", result);
        sceNetSocketClose(s);
        continue;
      }
      result = sceNetListen(s, 4);
      if (result < 0) {
        last = tracked("sceNetListen", result);
        sceNetSocketClose(s);
        continue;
      }
      unsigned length = sizeof a;
      result = sceNetGetsockname(s, (SceNetSockaddr *)&a, &length);
      if (result < 0 || !a.sin_port) {
        last = tracked("sceNetGetsockname", result < 0 ? result : -1);
        sceNetSocketClose(s);
        continue;
      }
      *bound_port = sceNetNtohs(a.sin_port);
      vd_error_reset();
      return s;
    }
  }
  return last;
}
int vd_accept(int l) {
  SceNetSockaddrIn a;
  unsigned n = sizeof a;
  int s = sceNetAccept(l, (SceNetSockaddr *)&a, &n);
  if (s >= 0) {
    int us = 5000000;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &us,
                     sizeof us);
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &us,
                     sizeof us);
    // A wide receive window keeps Wi-Fi busy while the card writes.
    int window = 512 * 1024;
    sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVBUF, &window, sizeof window);
  }
  return s;
}
int vd_recv(int s, void *p, size_t n) { return sceNetRecv(s, p, n, 0); }
int vd_send(int s, const void *p, size_t n) { return sceNetSend(s, p, n, 0); }
void vd_socket_close(int s) {
  if (s >= 0) {
    sceNetShutdown(s, SCE_NET_SHUT_RDWR);
    sceNetSocketClose(s);
  }
}
int vd_udp_open(uint16_t port, bool multicast) {
  int s = sceNetSocket("VitaDropMDNS", SCE_NET_AF_INET, SCE_NET_SOCK_DGRAM, SCE_NET_IPPROTO_UDP);
  if (s < 0)
    return tracked("sceNetSocket udp", s);
  int one = 1;
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEADDR, &one, sizeof one);
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_REUSEPORT, &one, sizeof one);
  SceNetSockaddrIn a = {0};
  a.sin_len = sizeof a;
  a.sin_family = SCE_NET_AF_INET;
  a.sin_port = sceNetHtons(port);
  a.sin_addr.s_addr = SCE_NET_INADDR_ANY;
  int r = sceNetBind(s, (SceNetSockaddr *)&a, sizeof a);
  if (r < 0) {
    sceNetSocketClose(s);
    return tracked("sceNetBind udp", r);
  }
  if (multicast) {
    SceNetIpMreq m = {0};
    sceNetInetPton(SCE_NET_AF_INET, "224.0.0.251", &m.imr_multiaddr);
    m.imr_interface.s_addr = SCE_NET_INADDR_ANY;
    r = sceNetSetsockopt(s, SCE_NET_IPPROTO_IP, SCE_NET_IP_ADD_MEMBERSHIP, &m, sizeof m);
    if (r < 0) {
      sceNetSocketClose(s);
      return tracked("IP_ADD_MEMBERSHIP", r);
    }
    int ttl = 255;
    sceNetSetsockopt(s, SCE_NET_IPPROTO_IP, SCE_NET_IP_MULTICAST_TTL, &ttl, sizeof ttl);
  }
  int us = 1000000;
  sceNetSetsockopt(s, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &us, sizeof us);
  return s;
}
int vd_udp_recv(int s, void *p, size_t n, uint32_t *ip, uint16_t *port) {
  SceNetSockaddrIn a = {0};
  unsigned len = sizeof a;
  int r = sceNetRecvfrom(s, p, n, 0, (SceNetSockaddr *)&a, &len);
  if (r < 0)
    return r == (int)SCE_NET_ERROR_EAGAIN || r == (int)SCE_NET_ERROR_EWOULDBLOCK ? 0 : r;
  *ip = a.sin_addr.s_addr;
  *port = sceNetNtohs(a.sin_port);
  return r;
}
int vd_udp_send(int s, const void *p, size_t n, uint32_t ip, uint16_t port) {
  SceNetSockaddrIn a = {0};
  a.sin_len = sizeof a;
  a.sin_family = SCE_NET_AF_INET;
  a.sin_port = sceNetHtons(port);
  a.sin_addr.s_addr = ip;
  return sceNetSendto(s, p, n, 0, (SceNetSockaddr *)&a, sizeof a);
}
#else
#include <arpa/inet.h>
#include <fcntl.h>
#include <dirent.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
struct VDDirectory { DIR *dir; char path[VD_PATH_MAX]; };
VDDirectory *vd_directory_open(const char *path) {
  DIR *directory = opendir(path);
  if (!directory) return NULL;
  VDDirectory *dir = malloc(sizeof *dir);
  if (!dir) { closedir(directory); return NULL; }
  dir->dir = directory;
  snprintf(dir->path, sizeof dir->path, "%s", path);
  return dir;
}
int vd_directory_next(VDDirectory *dir, VDDirEntry *entry) {
  struct dirent *e;
  while ((e = readdir(dir->dir))) {
    char path[VD_PATH_MAX];
    int n = snprintf(path, sizeof path, "%s/%s", dir->path, e->d_name);
    struct stat st;
    if (n < 0 || (size_t)n >= sizeof path || lstat(path, &st) ||
        (!S_ISDIR(st.st_mode) && !S_ISREG(st.st_mode))) continue;
    snprintf(entry->name, sizeof entry->name, "%s", e->d_name);
    entry->directory = S_ISDIR(st.st_mode);
    entry->size = st.st_size;
    return 1;
  }
  return 0;
}
void vd_directory_close(VDDirectory *dir) {
  closedir(dir->dir);
  free(dir);
}
int vd_file_type(const char *p) {
  struct stat st;
  if (lstat(p, &st) < 0) return 0;
  return S_ISDIR(st.st_mode) ? 1 : S_ISREG(st.st_mode) ? 2 : -1;
}
int vd_mtime(const char *p, uint64_t *stamp) {
  struct stat st;
  if (stat(p, &st) < 0) return -1;
#ifdef __APPLE__
  *stamp = (uint64_t)st.st_mtimespec.tv_sec * 1000000000ull + (uint64_t)st.st_mtimespec.tv_nsec;
#else
  *stamp = (uint64_t)st.st_mtim.tv_sec * 1000000000ull + (uint64_t)st.st_mtim.tv_nsec;
#endif
  return 0;
}
int vd_open(const char *p, int f) {
  int m = (f & VD_WRITE) ? ((f & VD_READ) ? O_RDWR : O_WRONLY) : O_RDONLY;
  if (f & VD_CREATE)
    m |= O_CREAT;
  if (f & VD_EXCLUSIVE)
    m |= O_EXCL;
  if (f & VD_TRUNCATE)
    m |= O_TRUNC;
  return tracked("open", open(p, m, 0600));
}
int vd_read(int fd, void *p, size_t n) {
  ssize_t r;
  do {
    r = read(fd, p, n);
  } while (r < 0 && errno == EINTR);
  return (int)r;
}
int vd_write(int fd, const void *p, size_t n) {
  ssize_t r;
  do {
    r = write(fd, p, n);
  } while (r < 0 && errno == EINTR);
  return (int)r;
}
int vd_close(int fd) { return close(fd); }
int vd_seek(int fd, uint64_t n) {
  return lseek(fd, (off_t)n, SEEK_SET) == (off_t)n ? 0 : -1;
}
int vd_truncate(int fd, uint64_t n) { return ftruncate(fd, (off_t)n); }
int vd_sync(int fd) { return tracked("fsync", fsync(fd)); }
int vd_sync_dir(const char *p) {
  int fd = open(p, O_RDONLY);
  if (fd < 0)
    return -1;
  int r = fsync(fd);
  close(fd);
  return r;
}
int64_t vd_size(const char *p) {
  struct stat s;
  return stat(p, &s) < 0 ? -1 : s.st_size;
}
int vd_mkdir(const char *p) {
  if (mkdir(p, 0700) == 0)
    return 0;
  struct stat s;
  return stat(p, &s) == 0 && S_ISDIR(s.st_mode) ? 0 : -1;
}
int vd_remove(const char *p) { return unlink(p); }
int vd_rmdir(const char *p) { return rmdir(p); }
int vd_move_new(const char *a, const char *b) {
  if (link(a, b) < 0)
    return -1;
  return unlink(a);
}
int vd_rename_new(const char *a, const char *b) {
  if (vd_file_type(b) != 0)
    return -1;
  return rename(a, b);
}
int vd_free_space(const char *p, uint64_t *bytes) {
  struct statvfs s;
  if (statvfs(p, &s) < 0)
    return tracked("statvfs", -1);
  *bytes = (uint64_t)s.f_bavail * s.f_frsize;
  return 0;
}
int vd_random(void *p, size_t n) {
  int f = open("/dev/urandom", O_RDONLY);
  if (f < 0)
    return -1;
  size_t at = 0;
  while (at < n) {
    int k = vd_read(f, (unsigned char *)p + at, n - at);
    if (k <= 0) {
      close(f);
      return -1;
    }
    at += k;
  }
  close(f);
  return 0;
}
uint64_t vd_now_ms(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}
void vd_sleep_ms(unsigned ms) {
  struct timespec t = {ms / 1000, (ms % 1000) * 1000000L};
  nanosleep(&t, NULL);
}
int vd_network_init(void) {
  signal(SIGPIPE, SIG_IGN);
  return 0;
}
int vd_ip_address(char out[16]) {
  strcpy(out, "127.0.0.1");
  return 0;
}
int vd_listen(const char *ip, uint16_t port, uint16_t *bound_port) {
  int s = socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0)
    return -1;
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  if (inet_pton(AF_INET, ip, &a.sin_addr) != 1 ||
      bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 4) < 0) {
    close(s);
    return -1;
  }
  socklen_t length = sizeof a;
  if (getsockname(s, (struct sockaddr *)&a, &length) < 0) {
    close(s);
    return -1;
  }
  *bound_port = ntohs(a.sin_port);
  return s;
}
int vd_accept(int l) {
  int s = accept(l, NULL, NULL);
  if (s >= 0) {
    struct timeval t = {5, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &t, sizeof t);
  }
  return s;
}
int vd_recv(int s, void *p, size_t n) { return (int)recv(s, p, n, 0); }
int vd_send(int s, const void *p, size_t n) { return (int)send(s, p, n, 0); }
void vd_socket_close(int s) {
  if (s >= 0) {
    shutdown(s, SHUT_RDWR);
    close(s);
  }
}
int vd_udp_open(uint16_t port, bool multicast) {
  int s = socket(AF_INET, SOCK_DGRAM, 0);
  if (s < 0)
    return -1;
  int one = 1;
  setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
#ifdef SO_REUSEPORT
  setsockopt(s, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = multicast ? htonl(INADDR_ANY) : htonl(INADDR_LOOPBACK);
  if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
    close(s);
    return -1;
  }
  if (multicast) {
    struct ip_mreq m = {0};
    inet_pton(AF_INET, "224.0.0.251", &m.imr_multiaddr);
    m.imr_interface.s_addr = htonl(INADDR_ANY);
    if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m) < 0) {
      close(s);
      return -1;
    }
  }
  struct timeval t = {1, 0};
  setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &t, sizeof t);
  return s;
}
int vd_udp_recv(int s, void *p, size_t n, uint32_t *ip, uint16_t *port) {
  struct sockaddr_in a = {0};
  socklen_t len = sizeof a;
  ssize_t r = recvfrom(s, p, n, 0, (struct sockaddr *)&a, &len);
  if (r < 0)
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR ? 0 : -1;
  *ip = a.sin_addr.s_addr;
  *port = ntohs(a.sin_port);
  return (int)r;
}
int vd_udp_send(int s, const void *p, size_t n, uint32_t ip, uint16_t port) {
  struct sockaddr_in a = {0};
  a.sin_family = AF_INET;
  a.sin_port = htons(port);
  a.sin_addr.s_addr = ip;
  return (int)sendto(s, p, n, 0, (struct sockaddr *)&a, sizeof a);
}
#endif
