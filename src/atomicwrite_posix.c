#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _GNU_SOURCE
#define _FILE_OFFSET_BITS 64
#endif

#include <atomicwrite/atomicwrite.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <libcocoa/darwin_files.h>
#else
#include <linux/fs.h>
#include <sys/random.h>
#include <sys/syscall.h>
#endif

#ifdef ATOMICWRITE_TEST_SYSCALLS
#include "fault_syscalls.h"
#define write test_write
#define pwrite test_pwrite
#define fsync test_fsync
#define close test_close
#define renameat test_renameat
#define unlinkat test_unlinkat
#ifdef __APPLE__
#define libcocoa_darwin_require_exclusive_rename test_require_exclusive_rename
#define libcocoa_darwin_rename_exclusive test_rename_exclusive
#endif
#endif

#ifdef __APPLE__
#define TEMP_TEMPLATE ".atomicwrite-~XXXXXX"
#else
#define TEMP_TEMPLATE ".atomicwrite-~0123456789abcdef01234567"
#endif

_Static_assert(sizeof(off_t) == sizeof(int64_t), "atomicwrite requires 64-bit file offsets");

struct atomicwrite_handle {
    int directory;
    int file;
    off_t length;
    dev_t device;
    ino_t inode;
    atomicwrite_mode mode;
    bool writable;
    char temporary[sizeof(TEMP_TEMPLATE)];
    char destination[];
};

static const atomicwrite_result ok = {ATOMICWRITE_OK, 0};
static const atomicwrite_result invalid_argument = {ATOMICWRITE_INVALID_ARGUMENT, 0};
static const atomicwrite_result invalid_state = {ATOMICWRITE_INVALID_STATE, 0};
static const atomicwrite_result range_error = {ATOMICWRITE_RANGE_ERROR, 0};

static atomicwrite_result system_error(atomicwrite_status status)
{
    return (atomicwrite_result){status, errno};
}

static int close_descriptor(int *descriptor)
{
    const int fd = *descriptor;
    *descriptor = -1;
    /* The descriptor number may be reused immediately after close. */
    return fd < 0 ? 0 : close(fd);
}

static int check_temporary(const atomicwrite_handle *handle, const char *name)
{
    struct stat info;
    if (fstatat(handle->directory, name, &info, AT_SYMLINK_NOFOLLOW) < 0)
        return -1;
    return info.st_dev != handle->device || info.st_ino != handle->inode;
}

#ifdef __APPLE__
static int create_temporary(atomicwrite_handle *handle, char path[PATH_MAX])
{
    if (libcocoa_darwin_fd_path(handle->directory, path, PATH_MAX) < 0)
        return -1;

    /* Keep the temporary name distinct even under case folding and normalization. */
    const char *pattern = strchr(handle->destination, '~') ?
                          ".atomicwrite-XXXXXX" : TEMP_TEMPLATE;
    const size_t length = strlen(path);
    const char *separator = path[length - 1] == '/' ? "" : "/";
    const int suffix = snprintf(path + length, PATH_MAX - length, "%s%s", separator, pattern);
    if (suffix < 0 || (size_t)suffix >= PATH_MAX - length) {
        errno = ENAMETOOLONG;
        return -1;
    }

    const int fd = mkstemp(path);
    if (fd < 0)
        return -1;
    handle->file = fd;

    struct stat info;
    if (fstat(fd, &info) < 0) {
        const int error = errno;
        unlink(path);
        errno = error;
        return -1;
    }
    handle->device = info.st_dev;
    handle->inode = info.st_ino;
    const char *name = strrchr(path, '/') + 1;
    const int staged = check_temporary(handle, name);
    if (staged != 0) {
        const int error = staged < 0 ? errno : ESTALE;
        struct stat entry;
        if (lstat(path, &entry) == 0 && entry.st_dev == info.st_dev && entry.st_ino == info.st_ino)
            unlink(path);
        errno = error;
        return -1;
    }
    strcpy(handle->temporary, name);
    return fcntl(fd, F_SETFD, FD_CLOEXEC);
}
#else
static int create_temporary(atomicwrite_handle *handle)
{
    const char *prefix = strchr(handle->destination, '~') ? ".atomicwrite-" : ".atomicwrite-~";
    const size_t prefix_size = strlen(prefix);
    char name[sizeof(TEMP_TEMPLATE)];
    memcpy(name, prefix, prefix_size);
    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        unsigned char random[12];
        ssize_t count;
        do {
            count = getrandom(random, sizeof(random), 0);
        } while (count < 0 && errno == EINTR);
        if (count != (ssize_t)sizeof(random)) {
            if (count >= 0)
                errno = EIO;
            return -1;
        }

        static const char hex[] = "0123456789abcdef";
        for (size_t i = 0; i < sizeof(random); ++i) {
            name[prefix_size + 2 * i] = hex[random[i] >> 4];
            name[prefix_size + 2 * i + 1] = hex[random[i] & 15];
        }
        name[prefix_size + 2 * sizeof(random)] = '\0';
        const int fd = openat(handle->directory, name, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0 && errno == EEXIST)
            continue;
        if (fd < 0)
            return -1;

        handle->file = fd;
        struct stat info;
        if (fstat(fd, &info) < 0) {
            const int error = errno;
            unlinkat(handle->directory, name, 0);
            errno = error;
            return -1;
        }
        handle->device = info.st_dev;
        handle->inode = info.st_ino;
        strcpy(handle->temporary, name);
        return 0;
    }
    errno = EEXIST;
    return -1;
}
#endif

atomicwrite_result atomicwrite_begin(const char *destination, atomicwrite_mode mode,
                                     atomicwrite_handle **out)
{
    if (!out)
        return invalid_argument;
    *out = NULL;
    if (!destination || (mode != ATOMICWRITE_REPLACE && mode != ATOMICWRITE_CREATE_NEW))
        return invalid_argument;

    const char *slash = strrchr(destination, '/');
    const char *name = slash ? slash + 1 : destination;
    if (!*name || strcmp(name, ".") == 0 || strcmp(name, "..") == 0)
        return invalid_argument;

    const size_t parent_size = slash ? (size_t)(name - destination) : 0;
    const size_t name_size = strlen(name);
    char path[PATH_MAX];
    if (parent_size >= sizeof(path) || name_size >= sizeof(path))
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ENAMETOOLONG};
    if (parent_size) {
        memcpy(path, destination, parent_size);
        path[parent_size] = '\0';
    } else {
        strcpy(path, ".");
    }

    atomicwrite_handle *handle = malloc(sizeof(*handle) + name_size + 1);
    if (!handle)
        return system_error(ATOMICWRITE_OPEN_FAILED);
    *handle = (atomicwrite_handle){.directory = -1, .file = -1, .mode = mode};
    memcpy(handle->destination, name, name_size + 1);

#ifdef __APPLE__
    handle->directory = open(path, O_SEARCH | O_CLOEXEC);
    const int created = handle->directory < 0 ? -1 : create_temporary(handle, path);
#else
    handle->directory = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    const int created = handle->directory < 0 ? -1 : create_temporary(handle);
#endif
    if (created < 0) {
        const atomicwrite_result result = system_error(ATOMICWRITE_OPEN_FAILED);
        atomicwrite_free(handle);
        return result;
    }

    handle->writable = true;
    *out = handle;
    return ok;
}

static atomicwrite_result write_bytes(atomicwrite_handle *handle, const void *data,
                                     size_t size, bool rewrite)
{
    if (!handle || !handle->writable)
        return invalid_state;
    if (!data && size != 0)
        return invalid_argument;
    const off_t limit = rewrite ? handle->length : INT64_MAX - handle->length;
    if (size > (uintmax_t)limit)
        return range_error;

    const unsigned char *bytes = data;
    off_t offset = 0;
    while (size != 0) {
        /* Keep each write within Darwin's request limit. Linux can return a short write. */
        const size_t chunk = size > INT_MAX ? INT_MAX : size;
        const ssize_t written = rewrite ? pwrite(handle->file, bytes, chunk, offset) :
                                         write(handle->file, bytes, chunk);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0) {
            handle->writable = false;
            return (atomicwrite_result){ATOMICWRITE_WRITE_FAILED, written == 0 ? EIO : errno};
        }
        offset += written;
        bytes += written;
        size -= (size_t)written;
    }
    if (!rewrite)
        handle->length += offset;
    return ok;
}

atomicwrite_result atomicwrite_append(atomicwrite_handle *handle,
                                      const void *data, size_t size)
{
    return write_bytes(handle, data, size, false);
}

atomicwrite_result atomicwrite_rewrite_prefix(atomicwrite_handle *handle,
                                              const void *data, size_t size)
{
    return write_bytes(handle, data, size, true);
}

static bool exclusive_unsupported(int error)
{
    return error == ENOTSUP || error == EOPNOTSUPP || error == ENOSYS;
}

#ifdef __APPLE__
static atomicwrite_result require_exclusive_rename(int dir)
{
    if (libcocoa_darwin_require_exclusive_rename(dir) < 0) {
        const int error = errno;
        return (atomicwrite_result){
            exclusive_unsupported(error) || error == EINVAL ? ATOMICWRITE_EXCLUSIVE_UNSUPPORTED :
                                                              ATOMICWRITE_PUBLISH_FAILED,
            error
        };
    }
    return ok;
}
#endif

static atomicwrite_result publish_exclusive(int dir, const char *from, const char *to)
{
#ifdef __APPLE__
    const atomicwrite_result support = require_exclusive_rename(dir);
    if (support.status != ATOMICWRITE_OK)
        return support;
    const int renamed = libcocoa_darwin_rename_exclusive(dir, from, dir, to);
#elif defined(ATOMICWRITE_TEST_SYSCALLS)
    const int renamed = test_renameat2(dir, from, dir, to, RENAME_NOREPLACE);
#elif defined(SYS_renameat2)
    const long renamed = syscall(SYS_renameat2, dir, from, dir, to, RENAME_NOREPLACE);
#else
    (void)dir;
    (void)from;
    (void)to;
    const int renamed = -1;
    errno = ENOSYS;
#endif
    if (renamed == 0)
        return ok;
#ifdef __linux__
    if (errno == EINVAL)
        return system_error(ATOMICWRITE_EXCLUSIVE_UNSUPPORTED);
#endif
    if (errno == EEXIST)
        return system_error(ATOMICWRITE_CONFLICT);
    if (exclusive_unsupported(errno))
        return system_error(ATOMICWRITE_EXCLUSIVE_UNSUPPORTED);
    return system_error(ATOMICWRITE_PUBLISH_FAILED);
}

static int sync_descriptor(int fd)
{
    int result;
    do {
        result = fsync(fd);
    } while (result < 0 && errno == EINTR);
    return result;
}

static atomicwrite_result publish(atomicwrite_handle *handle)
{
    const int dir = handle->directory;
    const int staged = check_temporary(handle, handle->temporary);
    if (staged != 0)
        return (atomicwrite_result){ATOMICWRITE_PUBLISH_FAILED, staged < 0 ? errno : ESTALE};

    if (handle->mode == ATOMICWRITE_CREATE_NEW) {
        const atomicwrite_result result = publish_exclusive(dir, handle->temporary, handle->destination);
        if (result.status != ATOMICWRITE_OK)
            return result;
    } else if (renameat(dir, handle->temporary, dir, handle->destination) < 0) {
        return system_error(ATOMICWRITE_PUBLISH_FAILED);
    }

    handle->temporary[0] = '\0';
    atomicwrite_result cleanup = ok;
#ifdef __linux__
    if (sync_descriptor(dir) < 0)
        cleanup = system_error(ATOMICWRITE_PUBLISHED_CLEANUP_FAILED);
#endif
    if (close_descriptor(&handle->directory) < 0 && cleanup.status == ATOMICWRITE_OK)
        cleanup = system_error(ATOMICWRITE_PUBLISHED_CLEANUP_FAILED);
    return cleanup;
}

atomicwrite_result atomicwrite_preserve_permissions(atomicwrite_handle *handle)
{
    if (!handle || !handle->writable)
        return invalid_state;
    struct stat info;
    if (fstatat(handle->directory, handle->destination, &info, AT_SYMLINK_NOFOLLOW) < 0)
        return errno == ENOENT ? ok : system_error(ATOMICWRITE_WRITE_FAILED);
    if (S_ISREG(info.st_mode) && fchmod(handle->file, info.st_mode & 07777) < 0)
        return system_error(ATOMICWRITE_WRITE_FAILED);
    return ok;
}

atomicwrite_result atomicwrite_commit(atomicwrite_handle *handle)
{
    if (!handle || !handle->writable)
        return invalid_state;
    handle->writable = false;

    if (sync_descriptor(handle->file) < 0)
        return system_error(ATOMICWRITE_SYNC_FAILED);
    if (close_descriptor(&handle->file) < 0)
        return system_error(ATOMICWRITE_CLOSE_FAILED);
    return publish(handle);
}

atomicwrite_result atomicwrite_cancel(atomicwrite_handle *handle)
{
    if (!handle)
        return ok;
    handle->writable = false;
    atomicwrite_result result = ok;
    if (close_descriptor(&handle->file) < 0)
        result = system_error(ATOMICWRITE_CLEANUP_FAILED);
    if (handle->temporary[0] != '\0') {
        const int staged = check_temporary(handle, handle->temporary);
        if (staged == 0) {
            int removed;
            do {
                removed = unlinkat(handle->directory, handle->temporary, 0);
            } while (removed < 0 && errno == EINTR);
            if (removed < 0 && errno != ENOENT)
                return system_error(ATOMICWRITE_CLEANUP_FAILED);
        } else if (staged < 0 && errno != ENOENT) {
            return system_error(ATOMICWRITE_CLEANUP_FAILED);
        }
        handle->temporary[0] = '\0';
    }
    if (close_descriptor(&handle->directory) < 0 && result.status == ATOMICWRITE_OK)
        result = system_error(ATOMICWRITE_CLEANUP_FAILED);
    return result;
}

atomicwrite_result atomicwrite_free(atomicwrite_handle *handle)
{
    const atomicwrite_result result = atomicwrite_cancel(handle);
    if (handle) {
        close_descriptor(&handle->directory);
        free(handle);
    }
    return result;
}
