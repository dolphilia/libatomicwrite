#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _POSIX_C_SOURCE 200809L
#endif

#include "test_support.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int original_directory;
static char fixture[] = "atomicwrite-test-XXXXXX";

void test_fail(const char *expression, const char *file, int line)
{
    fprintf(stderr, "%s:%d: %s (errno %d)\n", file, line, expression, errno);
    exit(EXIT_FAILURE);
}

void expect_result(atomicwrite_result result, atomicwrite_status status,
                   const char *expression, const char *file, int line)
{
    if (result.status != status || (status == ATOMICWRITE_OK && result.os_error != 0)) {
        fprintf(stderr, "%s:%d: %s returned status %d (OS error %d), expected %d\n",
                file, line, expression, result.status, result.os_error, status);
        exit(EXIT_FAILURE);
    }
}

void enter_fixture(void)
{
    original_directory = open(".", O_RDONLY | O_DIRECTORY);
    CHECK(original_directory >= 0);
    CHECK(mkdtemp(fixture) != NULL);
    CHECK(chdir(fixture) == 0);
}

void leave_fixture(void)
{
    CHECK(fchdir(original_directory) == 0);
    CHECK(close(original_directory) == 0);
    CHECK(rmdir(fixture) == 0);
}

void expect_no_temporary(void)
{
    DIR *directory = opendir(".");
    CHECK(directory != NULL);
    struct dirent *entry;
    errno = 0;
    while ((entry = readdir(directory)) != NULL)
        CHECK(strncmp(entry->d_name, ".atomicwrite-", sizeof(".atomicwrite-") - 1) != 0);
    CHECK(errno == 0);
    CHECK(closedir(directory) == 0);
}

void expect_absent(const char *path)
{
    struct stat info;
    CHECK(lstat(path, &info) == -1 && errno == ENOENT);
}

void make_file(const char *path, const char *contents)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    const size_t length = strlen(contents);
    CHECK(fwrite(contents, 1, length, file) == length);
    CHECK(fclose(file) == 0);
}

void read_exact(int fd, void *buffer, size_t length)
{
    unsigned char *bytes = buffer;
    while (length > 0) {
        const ssize_t count = read(fd, bytes, length);
        if (count < 0 && errno == EINTR)
            continue;
        CHECK(count > 0);
        bytes += count;
        length -= (size_t)count;
    }
}

void expect_bytes(const char *path, const void *contents, size_t length)
{
    const int fd = open(path, O_RDONLY);
    CHECK(fd >= 0);
    const unsigned char *expected = contents;
    unsigned char block[256];
    while (length > 0) {
        const size_t count = length < sizeof(block) ? length : sizeof(block);
        read_exact(fd, block, count);
        CHECK(memcmp(block, expected, count) == 0);
        expected += count;
        length -= count;
    }
    CHECK(read(fd, block, 1) == 0);
    CHECK(close(fd) == 0);
}

void expect_file(const char *path, const char *contents)
{
    expect_bytes(path, contents, strlen(contents));
}
