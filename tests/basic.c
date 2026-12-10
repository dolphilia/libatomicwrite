#define _POSIX_C_SOURCE 200809L

#include "test_support.h"

#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char destination[] = "output";

static void create(void)
{
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    expect_absent(destination);
    OK(atomicwrite_append(handle, "new", 3));
    expect_absent(destination);
    OK(atomicwrite_commit(handle));
    expect_file(destination, "new");
    EXPECT(atomicwrite_append(handle, "!", 1), ATOMICWRITE_INVALID_STATE);
    EXPECT(atomicwrite_rewrite_prefix(handle, "!", 1), ATOMICWRITE_INVALID_STATE);
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_free(handle));
    expect_file(destination, "new");
    CHECK(unlink(destination) == 0);
}

static void replace(void)
{
    umask(0022);
    make_file(destination, "original");
    CHECK(chmod(destination, 0644) == 0);
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    expect_file(destination, "original");
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(destination, "new");
    struct stat info;
    CHECK(stat(destination, &info) == 0);
    CHECK((info.st_mode & 0777) == 0600);

    /* Preserving keeps the permission bits of the file being replaced. */
    CHECK(chmod(destination, 0755) == 0);
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_preserve_permissions(handle));
    OK(atomicwrite_append(handle, "kept", 4));
    OK(atomicwrite_commit(handle));
    EXPECT(atomicwrite_preserve_permissions(handle), ATOMICWRITE_INVALID_STATE);
    OK(atomicwrite_free(handle));
    expect_file(destination, "kept");
    CHECK(stat(destination, &info) == 0);
    CHECK((info.st_mode & 0777) == 0755);
    CHECK(unlink(destination) == 0);

    /* Without a destination there is nothing to preserve. */
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_preserve_permissions(handle));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    CHECK(stat(destination, &info) == 0);
    CHECK((info.st_mode & 0777) == 0600);
    EXPECT(atomicwrite_preserve_permissions(NULL), ATOMICWRITE_INVALID_STATE);
    CHECK(unlink(destination) == 0);
}

static void conflict(void)
{
    make_file(destination, "original");
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_CONFLICT);
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    expect_file(destination, "original");
    OK(atomicwrite_free(handle));
    CHECK(unlink(destination) == 0);

    CHECK(mkdir(destination, 0700) == 0);
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_CONFLICT);
    OK(atomicwrite_free(handle));
    CHECK(rmdir(destination) == 0);
}

static void empty(void)
{
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_append(handle, NULL, 0));
    OK(atomicwrite_rewrite_prefix(handle, NULL, 0));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(destination, "");
    CHECK(unlink(destination) == 0);
}

static void append(void)
{
    atomicwrite_handle *handle;
    const unsigned char bytes[] = {0x00, 0x0a, 0x80, 0xff, 0x03, 0x00, 0x02, 0x00};
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_append(handle, NULL, 1), ATOMICWRITE_INVALID_ARGUMENT);
    EXPECT(atomicwrite_append(handle, bytes, SIZE_MAX), ATOMICWRITE_RANGE_ERROR);
    OK(atomicwrite_append(handle, bytes, 3));
    OK(atomicwrite_append(handle, bytes + 3, 1));
    OK(atomicwrite_append(handle, bytes + 4, sizeof(bytes) - 4));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_bytes(destination, bytes, sizeof(bytes));
    CHECK(unlink(destination) == 0);
}

static void rewrite(void)
{
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_rewrite_prefix(handle, "a", 1), ATOMICWRITE_RANGE_ERROR);
    OK(atomicwrite_append(handle, "??body", 6));
    EXPECT(atomicwrite_rewrite_prefix(handle, "too long", 8), ATOMICWRITE_RANGE_ERROR);
    OK(atomicwrite_rewrite_prefix(handle, "AB", 2));
    OK(atomicwrite_rewrite_prefix(handle, "X", 1));
    OK(atomicwrite_append(handle, "tail", 4));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(destination, "XBbodytail");
    CHECK(unlink(destination) == 0);
}

static void cancel(void)
{
    atomicwrite_handle *handle;
    make_file(destination, "original");
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_cancel(handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    OK(atomicwrite_free(handle));
    expect_file(destination, "original");
    CHECK(unlink(destination) == 0);

    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    OK(atomicwrite_free(handle));
    expect_absent(destination);
    OK(atomicwrite_cancel(NULL));
    OK(atomicwrite_free(NULL));
}

static void paths(void)
{
    atomicwrite_handle *handle;
    EXPECT(atomicwrite_begin("", ATOMICWRITE_CREATE_NEW, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    CHECK(handle == NULL);
    EXPECT(atomicwrite_begin("missing/output", ATOMICWRITE_CREATE_NEW, &handle), ATOMICWRITE_OPEN_FAILED);
    CHECK(handle == NULL);
    EXPECT(atomicwrite_begin("name/", ATOMICWRITE_CREATE_NEW, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    EXPECT(atomicwrite_begin(".", ATOMICWRITE_CREATE_NEW, &handle), ATOMICWRITE_INVALID_ARGUMENT);

    CHECK(symlink("target", destination) == 0);
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_CONFLICT);
    OK(atomicwrite_free(handle));
    expect_absent("target");
    make_file("target", "untouched");
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    struct stat info;
    CHECK(lstat(destination, &info) == 0 && S_ISREG(info.st_mode));
    expect_file(destination, "new");
    expect_file("target", "untouched");
    CHECK(unlink(destination) == 0);
    CHECK(unlink("target") == 0);

#ifdef __APPLE__
    char unicode_name[130 * 3 + 1];
#else
    char unicode_name[70 * 3 + 1];
#endif
    for (size_t i = 0; i < sizeof(unicode_name) - 1; i += 3)
        memcpy(unicode_name + i, "\xe9\x9f\xb3", 3);
    unicode_name[sizeof(unicode_name) - 1] = '\0';
    OK(atomicwrite_begin(unicode_name, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(unicode_name, "");
    CHECK(unlink(unicode_name) == 0);

    const int fixture = open(".", O_RDONLY | O_DIRECTORY);
    CHECK(fixture >= 0);
    CHECK(mkdir("parent", 0700) == 0);
    OK(atomicwrite_begin("parent/output", ATOMICWRITE_CREATE_NEW, &handle));
    CHECK(rename("parent", "moved") == 0);
    CHECK(mkdir("parent", 0700) == 0);
    CHECK(chdir("parent") == 0);
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_absent("output");
    expect_no_temporary();
    CHECK(fchdir(fixture) == 0);
    CHECK(close(fixture) == 0);
    expect_file("moved/output", "");
    CHECK(unlink("moved/output") == 0);
    CHECK(rmdir("moved") == 0);
    CHECK(rmdir("parent") == 0);
}

int main(int argc, char **argv)
{
    const struct {
        const char *name;
        void (*run)(void);
    } cases[] = {
        {"create", create}, {"replace", replace}, {"conflict", conflict}, {"empty", empty},
        {"append", append}, {"rewrite", rewrite}, {"cancel", cancel}, {"paths", paths}
    };
    CHECK(argc == 2);
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        if (strcmp(argv[1], cases[i].name) == 0) {
            enter_fixture();
            cases[i].run();
            expect_no_temporary();
            leave_fixture();
            return 0;
        }
    }
    CHECK(0);
    return 1;
}
