#include <atomicwrite/atomicwrite.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <wchar.h>
#endif

static void report(const char *operation, atomicwrite_result result)
{
    fprintf(stderr, "%s (status %d)", operation, (int)result.status);
    if (result.os_error) {
#ifdef _WIN32
        fprintf(stderr, " (Win32 error %d)", result.os_error);
#else
        fprintf(stderr, ": %s", strerror(result.os_error));
#endif
    }
    fputc('\n', stderr);
}

static int save(const char *path, atomicwrite_mode mode, int cancel)
{
    atomicwrite_handle *output;
    atomicwrite_result result = atomicwrite_begin(path, mode, &output);
    if (result.status == ATOMICWRITE_OK)
        result = atomicwrite_append(output, "length=00\n", sizeof("length=00\n") - 1);
    if (result.status == ATOMICWRITE_OK)
        result = atomicwrite_append(output, "hello", sizeof("hello") - 1);
    if (result.status == ATOMICWRITE_OK)
        result = atomicwrite_append(output, " world\n", sizeof(" world\n") - 1);
    if (result.status == ATOMICWRITE_OK)
        result = atomicwrite_rewrite_prefix(output, "length=12\n", sizeof("length=12\n") - 1);
    if (result.status == ATOMICWRITE_OK) {
        if (cancel)
            result = atomicwrite_cancel(output);
        else
            result = atomicwrite_commit(output);
    }

    if (result.status == ATOMICWRITE_PUBLISHED_CLEANUP_FAILED)
        report("output published, cleanup failed", result);
    else if (result.status != ATOMICWRITE_OK)
        report("save failed", result);
    const atomicwrite_result cleanup = atomicwrite_free(output);
    if (cleanup.status != ATOMICWRITE_OK)
        report("cleanup failed", cleanup);
    return (result.status == ATOMICWRITE_OK ||
            result.status == ATOMICWRITE_PUBLISHED_CLEANUP_FAILED) &&
           cleanup.status == ATOMICWRITE_OK ? EXIT_SUCCESS : EXIT_FAILURE;
}

static int usage(void)
{
    fputs("usage: atomicwrite_example DESTINATION [--cancel | --replace]\n", stderr);
    return EXIT_FAILURE;
}

#ifdef _WIN32
int wmain(int argc, wchar_t **argv)
{
    if (argc < 2 || argc > 3)
        return usage();
    const int cancel = argc == 3 && wcscmp(argv[2], L"--cancel") == 0;
    const int replace = argc == 3 && wcscmp(argv[2], L"--replace") == 0;
    if (argc == 3 && !cancel && !replace)
        return usage();

    const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[1], -1,
                                         NULL, 0, NULL, NULL);
    char *path = size ? malloc((size_t)size) : NULL;
    if (!path || !WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, argv[1], -1,
                                     path, size, NULL, NULL)) {
        fputs("cannot convert the destination to UTF-8\n", stderr);
        free(path);
        return EXIT_FAILURE;
    }
    const int result = save(path, replace ? ATOMICWRITE_REPLACE : ATOMICWRITE_CREATE_NEW, cancel);
    free(path);
    return result;
}
#else
int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3)
        return usage();
    const int cancel = argc == 3 && strcmp(argv[2], "--cancel") == 0;
    const int replace = argc == 3 && strcmp(argv[2], "--replace") == 0;
    if (argc == 3 && !cancel && !replace)
        return usage();
    return save(argv[1], replace ? ATOMICWRITE_REPLACE : ATOMICWRITE_CREATE_NEW, cancel);
}
#endif
