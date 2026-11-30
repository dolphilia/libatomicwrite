#ifndef ATOMICWRITE_TEST_FAULT_SYSCALLS_H
#define ATOMICWRITE_TEST_FAULT_SYSCALLS_H

#include <sys/types.h>

ssize_t test_write(int fd, const void *data, size_t size);
ssize_t test_pwrite(int fd, const void *data, size_t size, off_t offset);
int test_fsync(int fd);
int test_close(int fd);
int test_renameat(int from_dir, const char *from, int to_dir, const char *to);
#ifdef __APPLE__
int test_fgetattrlist(int fd, void *request, void *reply, size_t size, unsigned long options);
int test_renameatx_np(int from_dir, const char *from, int to_dir, const char *to, unsigned flags);
#else
int test_renameat2(int from_dir, const char *from, int to_dir, const char *to, unsigned flags);
#endif
int test_unlinkat(int dir, const char *name, int flags);

#endif
