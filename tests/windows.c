#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <atomicwrite/atomicwrite.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static const char destination[] = "output";
static const wchar_t wide_destination[] = L"output";

static void fail(const char *expression, int line)
{
    fprintf(stderr, "line %d: %s (Win32 error %lu)\n", line, expression, GetLastError());
    exit(1);
}

#define CHECK(expression) ((expression) ? (void)0 : fail(#expression, __LINE__))

static void expect(atomicwrite_result result, atomicwrite_status status, int line)
{
    if (result.status != status || (status == ATOMICWRITE_OK && result.os_error != 0)) {
        fprintf(stderr, "line %d: expected status %d, received %d (Win32 error %d)\n",
                line, (int)status, (int)result.status, result.os_error);
        exit(1);
    }
}

#define EXPECT(expression, status) expect((expression), (status), __LINE__)
#define OK(expression) EXPECT((expression), ATOMICWRITE_OK)

static void expect_absent(const wchar_t *path)
{
    CHECK(GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES && GetLastError() == ERROR_FILE_NOT_FOUND);
}

static void expect_handle(HANDLE file, const char *contents)
{
    char buffer[64];
    DWORD count;
    CHECK(ReadFile(file, buffer, sizeof(buffer), &count, NULL));
    CHECK(count == strlen(contents) && memcmp(buffer, contents, count) == 0);
}

static void expect_file(const wchar_t *path, const char *contents)
{
    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    expect_handle(file, contents);
    CHECK(CloseHandle(file));
}

static void make_file(const char *path, atomicwrite_mode mode, const char *contents)
{
    atomicwrite_handle *handle;
    OK(atomicwrite_begin(path, mode, &handle));
    OK(atomicwrite_append(handle, contents, strlen(contents)));
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
}

static void basic(void)
{
    atomicwrite_handle *handle;
    EXPECT(atomicwrite_begin("", ATOMICWRITE_REPLACE, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    CHECK(handle == NULL);
    EXPECT(atomicwrite_begin("output:stream", ATOMICWRITE_REPLACE, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    EXPECT(atomicwrite_begin("folder/..", ATOMICWRITE_REPLACE, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    EXPECT(atomicwrite_begin("folder\\", ATOMICWRITE_REPLACE, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    EXPECT(atomicwrite_begin("missing\\output", ATOMICWRITE_REPLACE, &handle), ATOMICWRITE_OPEN_FAILED);

    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    OK(atomicwrite_append(handle, NULL, 0));
    EXPECT(atomicwrite_rewrite_prefix(handle, "a", 1), ATOMICWRITE_RANGE_ERROR);
    OK(atomicwrite_append(handle, "00", 2));
    OK(atomicwrite_append(handle, "body", 4));
    OK(atomicwrite_rewrite_prefix(handle, "12", 2));
    OK(atomicwrite_append(handle, "tail", 4));
    expect_absent(wide_destination);
    OK(atomicwrite_commit(handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_INVALID_STATE);
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_free(handle));
    expect_file(wide_destination, "12bodytail");

    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_CONFLICT);
    OK(atomicwrite_free(handle));
    expect_file(wide_destination, "12bodytail");

    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "discard", 7));
    OK(atomicwrite_cancel(handle));
    OK(atomicwrite_free(handle));
    expect_file(wide_destination, "12bodytail");

    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    expect_file(wide_destination, "12bodytail");
    OK(atomicwrite_commit(handle));
    OK(atomicwrite_free(handle));
    expect_file(wide_destination, "");
    CHECK(DeleteFileW(wide_destination));
    CHECK(CreateDirectoryW(wide_destination, NULL));
    OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
    EXPECT(atomicwrite_commit(handle), ATOMICWRITE_CONFLICT);
    OK(atomicwrite_free(handle));
    CHECK(RemoveDirectoryW(wide_destination));
}

static void unicode_path(void)
{
    const wchar_t folder[] = L"\u97f3\u58f0";
    const wchar_t file[] = L"\u97f3\u58f0\\\u65e5\u672c-\U0001f3b5.wav";
    const char path[] = "\xe9\x9f\xb3\xe5\xa3\xb0/\xe6\x97\xa5\xe6\x9c\xac-\xf0\x9f\x8e\xb5.wav";
    CHECK(CreateDirectoryW(folder, NULL));
    make_file(path, ATOMICWRITE_CREATE_NEW, "unicode");
    expect_file(file, "unicode");
    CHECK(DeleteFileW(file));
    CHECK(RemoveDirectoryW(folder));

    atomicwrite_handle *handle;
    EXPECT(atomicwrite_begin("\xf0\x28\x8c\xbc", ATOMICWRITE_CREATE_NEW, &handle), ATOMICWRITE_INVALID_ARGUMENT);
    CHECK(handle == NULL);
}

static HANDLE test_event(const char *suffix, char name[64])
{
    CHECK(snprintf(name, 64, "Local\\atomicwrite-%lu-%s", GetCurrentProcessId(), suffix) > 0);
    HANDLE event = CreateEventA(NULL, TRUE, FALSE, name);
    CHECK(event && GetLastError() != ERROR_ALREADY_EXISTS);
    return event;
}

static HANDLE spawn_child(const char *mode, const char *ready, const char *release, const char *text)
{
    wchar_t image[MAX_PATH];
    const DWORD length = GetModuleFileNameW(NULL, image, MAX_PATH);
    CHECK(length > 0 && length < MAX_PATH);
    wchar_t command[MAX_PATH + 256];
    const int units = swprintf(command, sizeof(command) / sizeof(*command),
                               L"\"%ls\" %hs %hs %hs %hs", image, mode, ready, release, text);
    CHECK(units > 0);
    STARTUPINFOW startup = {.cb = sizeof(startup)};
    PROCESS_INFORMATION child;
    CHECK(CreateProcessW(image, command, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &child));
    CHECK(CloseHandle(child.hThread));
    return child.hProcess;
}

static void wait_signaled(HANDLE object)
{
    CHECK(WaitForSingleObject(object, 10000) == WAIT_OBJECT_0);
}

static DWORD wait_child(HANDLE process)
{
    wait_signaled(process);
    DWORD code;
    CHECK(GetExitCodeProcess(process, &code));
    CHECK(CloseHandle(process));
    return code;
}

static int child_scenario(int argc, char **argv)
{
    CHECK(argc >= 4);
    HANDLE ready = OpenEventA(EVENT_MODIFY_STATE, FALSE, argv[2]);
    HANDLE release = OpenEventA(SYNCHRONIZE, FALSE, argv[3]);
    CHECK(ready && release);
    int result = 0;
    if (strcmp(argv[1], "lock-child") == 0) {
        HANDLE file = CreateFileW(wide_destination, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                  NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        CHECK(file != INVALID_HANDLE_VALUE);
        CHECK(SetEvent(ready));
        wait_signaled(release);
        expect_handle(file, "original");
        CHECK(CloseHandle(file));
    } else {
        CHECK(strcmp(argv[1], "race-child") == 0 && argc == 5);
        atomicwrite_handle *handle;
        OK(atomicwrite_begin(destination, ATOMICWRITE_CREATE_NEW, &handle));
        OK(atomicwrite_append(handle, argv[4], strlen(argv[4])));
        CHECK(SetEvent(ready));
        wait_signaled(release);
        const atomicwrite_result committed = atomicwrite_commit(handle);
        if (committed.status == ATOMICWRITE_CONFLICT)
            result = 2;
        else
            OK(committed);
        OK(atomicwrite_free(handle));
    }
    CHECK(CloseHandle(ready));
    CHECK(CloseHandle(release));
    return result;
}

static void locked_destination(void)
{
    make_file(destination, ATOMICWRITE_CREATE_NEW, "original");
    char ready_name[64], release_name[64];
    HANDLE ready = test_event("ready", ready_name);
    HANDLE release = test_event("release", release_name);
    HANDLE child = spawn_child("lock-child", ready_name, release_name, "");
    wait_signaled(ready);

    atomicwrite_handle *handle;
    OK(atomicwrite_begin(destination, ATOMICWRITE_REPLACE, &handle));
    OK(atomicwrite_append(handle, "new", 3));
    const atomicwrite_result result = atomicwrite_commit(handle);
    EXPECT(result, ATOMICWRITE_PUBLISH_FAILED);
    CHECK(result.os_error == ERROR_SHARING_VIOLATION || result.os_error == ERROR_ACCESS_DENIED);
    expect_file(wide_destination, "original");
    OK(atomicwrite_free(handle));

    CHECK(SetEvent(release));
    CHECK(wait_child(child) == 0);
    CHECK(CloseHandle(ready));
    CHECK(CloseHandle(release));
    make_file(destination, ATOMICWRITE_REPLACE, "retry");
    expect_file(wide_destination, "retry");
    CHECK(DeleteFileW(wide_destination));
}

static void exclusive_race(void)
{
    char first_name[64], second_name[64], release_name[64];
    HANDLE first_ready = test_event("first", first_name);
    HANDLE second_ready = test_event("second", second_name);
    HANDLE release = test_event("release", release_name);
    HANDLE first = spawn_child("race-child", first_name, release_name, "first");
    HANDLE second = spawn_child("race-child", second_name, release_name, "second");
    wait_signaled(first_ready);
    wait_signaled(second_ready);
    expect_absent(wide_destination);
    CHECK(SetEvent(release));
    const DWORD first_result = wait_child(first);
    const DWORD second_result = wait_child(second);
    CHECK((first_result == 0 && second_result == 2) || (first_result == 2 && second_result == 0));
    expect_file(wide_destination, first_result == 0 ? "first" : "second");
    CHECK(DeleteFileW(wide_destination));
    CHECK(CloseHandle(first_ready));
    CHECK(CloseHandle(second_ready));
    CHECK(CloseHandle(release));
}

int main(int argc, char **argv)
{
    if (argc >= 4)
        return child_scenario(argc, argv);
    CHECK(argc == 2);

    wchar_t original[MAX_PATH], fixture[MAX_PATH];
    const DWORD length = GetCurrentDirectoryW(MAX_PATH, original);
    CHECK(length > 0 && length < MAX_PATH);
    CHECK(GetTempFileNameW(original, L"awt", 0, fixture) != 0);
    CHECK(DeleteFileW(fixture));
    CHECK(CreateDirectoryW(fixture, NULL));
    CHECK(SetCurrentDirectoryW(fixture));
    if (strcmp(argv[1], "basic") == 0)
        basic();
    else if (strcmp(argv[1], "unicode") == 0)
        unicode_path();
    else if (strcmp(argv[1], "locked_destination") == 0)
        locked_destination();
    else if (strcmp(argv[1], "exclusive_race") == 0)
        exclusive_race();
    else
        CHECK(0);
    CHECK(SetCurrentDirectoryW(original));
    CHECK(RemoveDirectoryW(fixture));
    return 0;
}
