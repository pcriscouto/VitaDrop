#ifndef VITADROP_EXPLORER_H
#define VITADROP_EXPLORER_H
#include "storage.h"
int explorer_resolve(Storage *storage, const char *remote, bool write, char out[VD_PATH_MAX]);
int explorer_list(Storage *storage, const char *remote, unsigned skip, char *json, size_t capacity);
int explorer_mkdir(Storage *storage, const char *remote);
int explorer_rmdir(Storage *storage, const char *remote);
int explorer_info(Storage *storage, const char *remote, uint64_t *size, char hash[65]);
int explorer_read(Storage *storage, const char *remote, uint64_t offset, unsigned char *bytes, size_t capacity);
int explorer_mutate(Storage *storage, const char *operation, const char *id,
                    const char *source, const char *target, const char *hash);
#endif
