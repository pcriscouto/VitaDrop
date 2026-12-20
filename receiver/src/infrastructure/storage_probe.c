#include "storage_probe.h"
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/rng.h>
#include <stdio.h>
#include <string.h>

static void probe_volume(FILE *report, const char *root) {
  int directory = sceIoDopen(root);
  int entries = 0, list_result = directory;
  if (directory >= 0) {
    SceIoDirent entry;
    while ((list_result = sceIoDread(directory, &entry)) > 0)
      entries++;
    sceIoDclose(directory);
  }
  fprintf(report, "%s list=%08X entries=%d\n", root, (unsigned)list_result, entries);
  char parent[128], dir[128], first[160], second[160];
  unsigned nonce;
  if (sceKernelGetRandomNumber(&nonce, sizeof nonce) < 0)
    return;
  snprintf(parent, sizeof parent, "%s/data", root);
  snprintf(dir, sizeof dir, "%.96s/.vitadrop-probe-%08X", parent, nonce);
  int created = sceIoMkdir(dir, 0700);
  fprintf(report, "%s mkdir=%08X\n", root, (unsigned)created);
  if (created < 0)
    return;
  snprintf(first, sizeof first, "%s/test.bin", dir);
  snprintf(second, sizeof second, "%s/renamed.bin", dir);
  static const char payload[] = "VitaDrop synthetic probe v1";
  int fd = sceIoOpen(first, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_EXCL, 0600);
  int write_result = fd, sync_result = fd;
  if (fd >= 0) {
    write_result = sceIoWrite(fd, payload, sizeof payload);
    sync_result = sceIoSyncByFd(fd, 0);
    sceIoClose(fd);
  }
  int rename_result = fd < 0 ? fd : sceIoRename(first, second);
  char data[sizeof payload] = {0};
  int rd = sceIoOpen(second, SCE_O_RDONLY, 0), read_result = rd;
  if (rd >= 0) {
    read_result = sceIoRead(rd, data, sizeof data);
    sceIoClose(rd);
  }
  fprintf(report, "%s write=%08X sync=%08X rename=%08X read=%08X match=%d\n",
          root, (unsigned)write_result, (unsigned)sync_result,
          (unsigned)rename_result, (unsigned)read_result,
          read_result == sizeof data && !memcmp(data, payload, sizeof data));
  sceIoRemove(first);
  sceIoRemove(second);
  fprintf(report, "%s cleanup=%08X\n", root, (unsigned)sceIoRmdir(dir));
}

void storage_probe_run(void) {
  FILE *report = fopen("ux0:data/VitaDrop/storage-probe.txt", "w");
  if (!report)
    return;
  const char *volumes[] = {"ux0:", "uma0:", "imc0:", "ur0:"};
  for (unsigned i = 0; i < sizeof volumes / sizeof *volumes; i++)
    probe_volume(report, volumes[i]);
  fclose(report);
}
