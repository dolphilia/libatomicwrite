#define _POSIX_C_SOURCE 200809L

#include "test_support.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static const char destination[] = "output";

static int wait_for(pid_t child)
{
    int status;
    CHECK(waitpid(child, &status, 0) == child);
    CHECK(WIFEXITED(status));
    return WEXITSTATUS(status);
}

static void exclusive_race(void)
{
    int ready[2], start[2];
    CHECK(pipe(ready) == 0);
    CHECK(pipe(start) == 0);
    pid_t children[2];
    const char *const texts[] = {"first writer", "second writer"};
    for (size_t i = 0; i < 2; ++i) {
        children[i] = fork();
        CHECK(children[i] >= 0);
        if (children[i] == 0) {
            CHECK(close(ready[0]) == 0);
            CHECK(close(start[1]) == 0);
            atomicwrite_handle *handle;
            OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
            OK(atomicwrite_append(handle, texts[i], strlen(texts[i])));
            CHECK(write(ready[1], "r", 1) == 1);
            char token;
            read_exact(start[0], &token, 1);
            CHECK(token == 's');
            const atomicwrite_result result = atomicwrite_commit(handle);
            OK(atomicwrite_free(handle));
            if (result.status == ATOMICWRITE_CONFLICT)
                _exit(2);
            OK(result);
            _exit(0);
        }
    }
    CHECK(close(ready[1]) == 0);
    CHECK(close(start[0]) == 0);
    char tokens[2];
    read_exact(ready[0], tokens, sizeof(tokens));
    expect_absent(destination);
    CHECK(write(start[1], "ss", 2) == 2);
    CHECK(close(start[1]) == 0);
    CHECK(close(ready[0]) == 0);
    const int first = wait_for(children[0]);
    const int second = wait_for(children[1]);
    CHECK((first == 0 && second == 2) || (first == 2 && second == 0));
    expect_file(destination, texts[first == 0 ? 0 : 1]);
    CHECK(unlink(destination) == 0);
}

static char read_version(char *buffer, const char *old, const char *next, size_t size)
{
    const int fd = open(destination, O_RDONLY);
    CHECK(fd >= 0);
    read_exact(fd, buffer, size);
    char extra;
    CHECK(read(fd, &extra, 1) == 0);
    CHECK(close(fd) == 0);
    CHECK(memcmp(buffer, old, size) == 0 || memcmp(buffer, next, size) == 0);
    return buffer[0];
}

static void reader_during_replace(void)
{
    const size_t size = 512 * 1024;
    char *old = malloc(size + 1);
    char *next = malloc(size);
    char *buffer = malloc(size);
    CHECK(old && next && buffer);
    memset(old, 'o', size);
    old[size] = '\0';
    memset(next, 'n', size);
    make_file(destination, old);

    int staged[2], observed[2];
    CHECK(pipe(staged) == 0);
    CHECK(pipe(observed) == 0);
    const pid_t reader = fork();
    CHECK(reader >= 0);
    if (reader == 0) {
        CHECK(close(staged[1]) == 0);
        CHECK(close(observed[0]) == 0);
        char signal;
        read_exact(staged[0], &signal, 1);
        CHECK(read_version(buffer, old, next, size) == 'o');
        CHECK(write(observed[1], "o", 1) == 1);
        while (read_version(buffer, old, next, size) == 'o')
            continue;
        _exit(0);
    }
    CHECK(close(staged[0]) == 0);
    CHECK(close(observed[1]) == 0);

    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, next, size / 2));
    CHECK(write(staged[1], "s", 1) == 1);
    char signal;
    read_exact(observed[0], &signal, 1);
    CHECK(signal == 'o');
    OK(atomicwrite_append(handle, next + size / 2, size / 2));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));

    CHECK(wait_for(reader) == 0);
    CHECK(close(staged[1]) == 0);
    CHECK(close(observed[0]) == 0);
    expect_bytes(destination, next, size);
    CHECK(unlink(destination) == 0);
    free(buffer);
    free(next);
    free(old);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    enter_fixture();
    if (strcmp(argv[1], "exclusive_race") == 0)
        exclusive_race();
    else if (strcmp(argv[1], "reader_during_replace") == 0)
        reader_during_replace();
    else
        CHECK(0);
    expect_no_temporary();
    leave_fixture();
    return 0;
}
