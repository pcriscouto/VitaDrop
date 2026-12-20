#ifndef VITADROP_STORAGE_H
#define VITADROP_STORAGE_H
#include "platform.h"
/* Larger blocks mean fewer TLS handshakes; clients read block_max from the
 * transfer status and older ones keep sending 4 MiB. */
#define VD_BLOCK_MAX (32u * 1024u * 1024u)
#include "domain/file_name.h"
#define VD_NAME_MAX VD_FILE_NAME_MAX
#define VD_ID_LEN 32
#define VD_HASH_LEN 64
#define VD_MAX_FILE (UINT64_C(4294967295))
typedef struct {
  char id[33], name[VD_NAME_MAX + 1], hash[65], replace_hash[65], destination[VD_PATH_MAX], location[VD_PATH_MAX];
  uint64_t size, offset;
  bool complete, identical;
} Transfer;
typedef struct {
  char base[VD_PATH_MAX], state[VD_PATH_MAX], received[VD_PATH_MAX];
} Storage;
int storage_init(Storage *s, const char *base);
int storage_get(Storage *s, const char *id, Transfer *t);
int storage_create(Storage *s, const Transfer *proposal, Transfer *t);
#include <mbedtls/sha256.h>
/* An open upload block. Bytes are hashed as they arrive, so finishing a large
 * file needs no second pass over the memory card. */
typedef struct {
  int fd;
  bool hashing;
  uint64_t start;
  mbedtls_sha256_context before, sha;
} StorageBlock;
int storage_begin_block(Storage *s, Transfer *t, uint64_t offset, size_t count,
                        StorageBlock *block);
int storage_write_block(StorageBlock *block, const void *data, size_t len);
void storage_abort_block(StorageBlock *block);
int storage_commit_block(Storage *s, Transfer *t, StorageBlock *block, size_t count);
int storage_finish(Storage *s, Transfer *t);
int storage_relocate(Storage *s, const char *id, const char *remote);
int storage_delete(Storage *s, const char *id);
int storage_file_hash(const char *path, uint64_t *size, char hash[65]);
/* Reports progress of long hashes (>= 32 MiB) so the UI can show verification. */
typedef void (*StorageHashObserver)(void *context, uint64_t done, uint64_t total, bool finished);
void storage_set_hash_observer(StorageHashObserver observer, void *context);
bool valid_hex(const char *s, size_t n);
void hex_encode(const unsigned char *data, size_t len, char *out);
int hex_decode(const char *text, unsigned char *out, size_t capacity);
bool parse_u64(const char *text, uint64_t *value);
int write_all(int fd, const void *data, size_t len);
int load_bytes(const char *path, unsigned char *data, size_t limit);
int save_new(const char *path, const void *data, size_t len);
#endif
