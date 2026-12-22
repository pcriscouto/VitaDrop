#ifndef VITADROP_PLATFORM_H
#define VITADROP_PLATFORM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#define VD_PATH_MAX 512
#define VD_READ 1
#define VD_WRITE 2
#define VD_CREATE 4
#define VD_EXCLUSIVE 8
#define VD_TRUNCATE 16
#define VD_PUBLIC 32 /* readable by the app being installed */
int vd_open(const char *path, int flags);
int vd_read(int fd, void *data, size_t size);
int vd_write(int fd, const void *data, size_t size);
int vd_close(int fd);
int vd_seek(int fd, uint64_t offset);
int vd_truncate(int fd, uint64_t size);
int vd_sync(int fd);
int vd_sync_dir(const char *path);
int64_t vd_size(const char *path);
int vd_mkdir(const char *path);
int vd_remove(const char *path);
int vd_rmdir(const char *path);
int vd_move_new(const char *source, const char *destination);
/* Same volume, files or folders, never over something that exists. */
int vd_rename_new(const char *source, const char *destination);
int vd_free_space(const char *path, uint64_t *bytes);
int vd_random(void *buffer, size_t size);
uint64_t vd_now_ms(void);
void vd_sleep_ms(unsigned ms);
void vd_error_reset(void);
int vd_last_error(void);
const char *vd_last_operation(void);
int vd_network_init(void);
int vd_listen(const char *ip, uint16_t port, uint16_t *bound_port);
int vd_accept(int listener);
int vd_recv(int socket, void *data, size_t size);
int vd_send(int socket, const void *data, size_t size);
void vd_socket_close(int socket);
int vd_ip_address(char out[16]);
/* UDP for the mDNS responder. With multicast, the socket joins 224.0.0.251.
 * Receives wait at most about one second and return 0 on timeout. Addresses
 * are IPv4 in network byte order. */
int vd_udp_open(uint16_t port, bool multicast);
int vd_udp_recv(int socket, void *data, size_t size, uint32_t *from_ip, uint16_t *from_port);
int vd_udp_send(int socket, const void *data, size_t size, uint32_t ip, uint16_t port);
typedef struct {
  char name[256];
  uint64_t size;
  bool directory;
} VDDirEntry;
typedef struct VDDirectory VDDirectory;
VDDirectory *vd_directory_open(const char *path);
int vd_directory_next(VDDirectory *directory, VDDirEntry *entry);
void vd_directory_close(VDDirectory *directory);
/* 1 directory, 2 regular file, 0 absent or inaccessible, -1 other. */
int vd_file_type(const char *path);
/* Modification stamp, comparable only with another stamp of the same file. */
int vd_mtime(const char *path, uint64_t *stamp);
#endif
