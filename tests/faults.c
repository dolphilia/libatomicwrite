#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _GNU_SOURCE
#endif

#include "fault_syscalls.h"
#include "test_support.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifdef __APPLE__
#include <sys/attr.h>
#else
#include <linux/fs.h>
#include <sys/syscall.h>
#endif

typedef enum {
    NONE, SHORT_IO, WRITE_FAILURE, REWRITE_FAILURE, SYNC_FAILURE, CLOSE_FAILURE,
    PUBLISH_FAILURE, EXCLUSIVE_UNSUPPORTED, EXCLUSIVE_CAPABILITY_MISSING, CLEANUP_FAILURE,
    PUBLISHED_CLEANUP_FAILURE, DIRECTORY_SYNC_FAILURE
} fault;

static fault active;
static unsigned writes, rewrites, syncs, publications, removals;
static const char destination[] = "output";
static const unsigned char original[] = {'o', 'l', 'd', 0, 0xff};

static int fail_with(int error)
{
    errno = error;
    return -1;
}

ssize_t test_write(int fd, const void *data, size_t size)
{
    ++writes;
    if (active == SHORT_IO && writes == 1)
        return fail_with(EINTR);
    if (active == WRITE_FAILURE && writes == 2)
        return fail_with(ENOSPC);
    if ((active == SHORT_IO || active == WRITE_FAILURE) && size > 2)
        size = 2;
    return write(fd, data, size);
}

ssize_t test_pwrite(int fd, const void *data, size_t size, off_t offset)
{
    ++rewrites;
    if (active == SHORT_IO && rewrites == 1)
        return fail_with(EINTR);
    if (active == REWRITE_FAILURE && rewrites == 2)
        return fail_with(EIO);
    if ((active == SHORT_IO || active == REWRITE_FAILURE) && size > 1)
        size = 1;
    return pwrite(fd, data, size, offset);
}

int test_fsync(int fd)
{
    ++syncs;
    if (active == SHORT_IO && syncs == 1)
        return fail_with(EINTR);
    if (active == SYNC_FAILURE)
        return fail_with(EIO);
    if (active == DIRECTORY_SYNC_FAILURE) {
        struct stat info;
        CHECK(fstat(fd, &info) == 0);
        if (S_ISDIR(info.st_mode)) {
            CHECK(publications == 1);
            return fail_with(EIO);
        }
    }
    return fsync(fd);
}

int test_close(int fd)
{
    struct stat info;
    CHECK(fstat(fd, &info) == 0);
    const int result = close(fd);
    if (result == 0 && ((active == CLOSE_FAILURE && S_ISREG(info.st_mode)) ||
                        (active == PUBLISHED_CLEANUP_FAILURE && S_ISDIR(info.st_mode))))
        return fail_with(EIO);
    return result;
}

#ifdef __APPLE__
int test_fgetattrlist(int fd, void *request, void *reply, size_t size, unsigned long options)
{
    if (active == EXCLUSIVE_CAPABILITY_MISSING) {
        const uint32_t length = (uint32_t)size;
        memset(reply, 0, size);
        memcpy(reply, &length, sizeof(length));
        return 0;
    }
    return fgetattrlist(fd, request, reply, size, options);
}
#endif

int test_renameat(int from_dir, const char *from, int to_dir, const char *to)
{
    ++publications;
    if (active == PUBLISH_FAILURE)
        return fail_with(EACCES);
    return renameat(from_dir, from, to_dir, to);
}

#ifdef __APPLE__
int test_renameatx_np(int from_dir, const char *from, int to_dir, const char *to, unsigned flags)
{
    ++publications;
    CHECK(flags == RENAME_EXCL);
    if (active == EXCLUSIVE_UNSUPPORTED)
        return fail_with(ENOTSUP);
    return renameatx_np(from_dir, from, to_dir, to, flags);
}
#else
int test_renameat2(int from_dir, const char *from, int to_dir, const char *to, unsigned flags)
{
    ++publications;
    CHECK(flags == RENAME_NOREPLACE);
    if (active == EXCLUSIVE_UNSUPPORTED)
        return fail_with(EINVAL);
    return (int)syscall(SYS_renameat2, from_dir, from, to_dir, to, flags);
}
#endif

int test_unlinkat(int dir, const char *name, int flags)
{
    ++removals;
    if (active == CLEANUP_FAILURE && removals == 1)
        return fail_with(EACCES);
    return unlinkat(dir, name, flags);
}

static void original_file(void)
{
    FILE *file = fopen(destination, "wb");
    CHECK(file != NULL);
    CHECK(fwrite(original, 1, sizeof(original), file) == sizeof(original));
    CHECK(fclose(file) == 0);
}

static void short_io(void)
{
    active = SHORT_IO;
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_append(handle, "???payload", 10));
    OK(atomicwrite_rewrite_prefix(handle, "hdr", 3));
    OK(atomicwrite_append(handle, "-end", 4));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    CHECK(writes == 8 && rewrites == 4 && publications == 1);
#ifdef __linux__
    CHECK(syncs == 3);
#else
    CHECK(syncs == 2);
#endif
    expect_file(destination, "hdrpayload-end");
}

static void fail_then_retry(fault scenario, atomicwrite_status status, int error)
{
    original_file();
    active = scenario;
    atomicwrite_handle *handle;
    const atomicwrite_mode mode = scenario == EXCLUSIVE_UNSUPPORTED ||
                                  scenario == EXCLUSIVE_CAPABILITY_MISSING ?
                                  ATOMICWRITE_CREATE_NEW : ATOMICWRITE_REPLACE;
    OK(atomicwrite_begin(destination, mode, &handle));
    const atomicwrite_result append = atomicwrite_append(handle, "new data", 8);
    atomicwrite_result result;
    if (scenario == WRITE_FAILURE) {
        result = append;
        CHECK(writes == 2);
    } else {
        OK(append);
        if (scenario == REWRITE_FAILURE) {
            result = atomicwrite_rewrite_prefix(handle, "hdr", 3);
            CHECK(rewrites == 2);
        } else {
            result = atomicwrite_commit(handle);
        }
    }
    EXPECT(result, status);
    CHECK(result.os_error == error);
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    EXPECT(atomicwrite_append(handle, "!", 1), ATOMICWRITE_INVALID_STATE);
    expect_bytes(destination, original, sizeof(original));
    const unsigned expected_publications = scenario == PUBLISH_FAILURE || scenario == EXCLUSIVE_UNSUPPORTED;
    CHECK(publications == expected_publications);
    active = NONE;
    OK(atomicwrite_free(handle));
    expect_no_temporary();

    if (mode == ATOMICWRITE_CREATE_NEW)
        CHECK(unlink(destination) == 0);
    OK(atomicwrite_begin(destination, mode, &handle));
    OK(atomicwrite_append(handle, "retry", 5));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(destination, "retry");
}

static void cleanup_failure(void)
{
    original_file();
    active = CLEANUP_FAILURE;
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    const atomicwrite_result result = atomicwrite_cancel(handle);
    EXPECT(result, ATOMICWRITE_CLEANUP_FAILED);
    CHECK(result.os_error == EACCES && removals == 1);
    expect_bytes(destination, original, sizeof(original));
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_free(handle));
    CHECK(removals == 2);
}

static void published_cleanup_failure(fault scenario)
{
    original_file();
    active = scenario;
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "complete", 8));
    const atomicwrite_result result = atomicwrite_commit(handle);
    EXPECT(result, ATOMICWRITE_PUBLISHED_CLEANUP_FAILED);
    CHECK(result.os_error == EIO && publications == 1);
    expect_file(destination, "complete");
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_free(handle));
    CHECK(removals == 0);
    expect_file(destination, "complete");
}

int main(int argc, char **argv)
{
    const struct {
        const char *name;
        fault scenario;
        atomicwrite_status status;
        int error;
    } cases[] = {
        {"write_failure", WRITE_FAILURE, ATOMICWRITE_WRITE_FAILED, ENOSPC},
        {"rewrite_failure", REWRITE_FAILURE, ATOMICWRITE_WRITE_FAILED, EIO},
        {"sync_failure", SYNC_FAILURE, ATOMICWRITE_SYNC_FAILED, EIO},
        {"close_failure", CLOSE_FAILURE, ATOMICWRITE_CLOSE_FAILED, EIO},
        {"publish_failure", PUBLISH_FAILURE, ATOMICWRITE_PUBLISH_FAILED, EACCES},
#ifdef __APPLE__
        {"exclusive_unsupported", EXCLUSIVE_UNSUPPORTED, ATOMICWRITE_EXCLUSIVE_UNSUPPORTED, ENOTSUP},
        {"exclusive_capability_missing", EXCLUSIVE_CAPABILITY_MISSING,
         ATOMICWRITE_EXCLUSIVE_UNSUPPORTED, ENOTSUP}
#else
        {"exclusive_unsupported", EXCLUSIVE_UNSUPPORTED, ATOMICWRITE_EXCLUSIVE_UNSUPPORTED, EINVAL}
#endif
    };
    CHECK(argc == 2);
    enter_fixture();
    if (strcmp(argv[1], "short_io") == 0)
        short_io();
    else if (strcmp(argv[1], "cleanup_failure") == 0)
        cleanup_failure();
    else if (strcmp(argv[1], "published_cleanup_failure") == 0)
        published_cleanup_failure(PUBLISHED_CLEANUP_FAILURE);
    else if (strcmp(argv[1], "directory_sync_failure") == 0)
        published_cleanup_failure(DIRECTORY_SYNC_FAILURE);
    else {
        size_t i = 0;
        while (i < sizeof(cases) / sizeof(cases[0]) && strcmp(argv[1], cases[i].name) != 0)
            ++i;
        CHECK(i < sizeof(cases) / sizeof(cases[0]));
        fail_then_retry(cases[i].scenario, cases[i].status, cases[i].error);
    }
    expect_no_temporary();
    CHECK(unlink(destination) == 0);
    leave_fixture();
    return 0;
}
