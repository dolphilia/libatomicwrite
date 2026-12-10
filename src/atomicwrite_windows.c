#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <bcrypt.h>

#include <atomicwrite/atomicwrite.h>

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <wchar.h>

struct atomicwrite_handle {
    HANDLE file;
    int64_t length;
    atomicwrite_mode mode;
    bool writable;
    wchar_t *destination;
    wchar_t *temporary;
};

static const atomicwrite_result ok = {ATOMICWRITE_OK, 0};
static const atomicwrite_result invalid_argument = {ATOMICWRITE_INVALID_ARGUMENT, 0};
static const atomicwrite_result invalid_state = {ATOMICWRITE_INVALID_STATE, 0};
static const atomicwrite_result range_error = {ATOMICWRITE_RANGE_ERROR, 0};

static atomicwrite_result system_error(atomicwrite_status status)
{
    return (atomicwrite_result){status, (int)GetLastError()};
}

static bool close_file(atomicwrite_handle *handle)
{
    if (handle->file == INVALID_HANDLE_VALUE)
        return true;
    if (!CloseHandle(handle->file))
        return false;
    handle->file = INVALID_HANDLE_VALUE;
    return true;
}

static const wchar_t *path_leaf(const wchar_t *path)
{
    const wchar_t *leaf = path;
    for (; *path; ++path) {
        if (*path == L'\\' || *path == L'/')
            leaf = path + 1;
    }
    return leaf;
}

static bool valid_leaf(const wchar_t *name)
{
    const size_t length = wcslen(name);
    return length && name[length - 1] != L'.' && name[length - 1] != L' ' &&
           wcspbrk(name, L":*?\"<>|") == NULL;
}

static atomicwrite_result resolve_destination(const char *path, wchar_t **out)
{
    int units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, NULL, 0);
    if (!units)
        return system_error(ATOMICWRITE_INVALID_ARGUMENT);
    if (units > 32767)
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_FILENAME_EXCED_RANGE};
    wchar_t *input = malloc((size_t)units * sizeof(*input));
    if (!input)
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_NOT_ENOUGH_MEMORY};
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, path, -1, input, units)) {
        const atomicwrite_result error = system_error(ATOMICWRITE_INVALID_ARGUMENT);
        free(input);
        return error;
    }

    const wchar_t *leaf = path_leaf(input);
    if (leaf == input && units >= 3 && input[1] == L':')
        leaf += 2;
    if (!valid_leaf(leaf) || wcsncmp(input, L"\\\\.\\", 4) == 0) {
        free(input);
        return invalid_argument;
    }

    /* Resolve once so that later writes cannot be redirected by changing the working directory. */
    const DWORD capacity = GetFullPathNameW(input, 0, NULL, NULL);
    if (!capacity || capacity > 32768) {
        const atomicwrite_result error = {
            ATOMICWRITE_OPEN_FAILED, capacity ? ERROR_FILENAME_EXCED_RANGE : (int)GetLastError()
        };
        free(input);
        return error;
    }
    wchar_t *absolute = malloc(capacity * sizeof(*absolute));
    if (!absolute) {
        free(input);
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_NOT_ENOUGH_MEMORY};
    }
    const DWORD length = GetFullPathNameW(input, capacity, absolute, NULL);
    const DWORD error = length ? ERROR_FILENAME_EXCED_RANGE : GetLastError();
    free(input);
    if (!length || length >= capacity) {
        free(absolute);
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, (int)error};
    }
    leaf = path_leaf(absolute);
    if (leaf == absolute || !valid_leaf(leaf) ||
        wcsncmp(absolute, L"\\\\.\\", 4) == 0) {
        free(absolute);
        return invalid_argument;
    }
    *out = absolute;
    return ok;
}

static atomicwrite_result create_temporary(atomicwrite_handle *handle)
{
    const wchar_t *destination = path_leaf(handle->destination);
    const size_t parent_length = (size_t)(destination - handle->destination);
    /* An uppercase 8.3 name needs no alternate short name, even on FAT. */
    const wchar_t pattern[] = L"AW000000.000";
    const size_t name_units = sizeof(pattern) / sizeof(*pattern);
    handle->temporary = malloc((parent_length + name_units) * sizeof(*handle->temporary));
    if (!handle->temporary)
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_NOT_ENOUGH_MEMORY};
    wmemcpy(handle->temporary, handle->destination, parent_length);
    wchar_t *name = handle->temporary + parent_length;
    wmemcpy(name, pattern, name_units);

    for (unsigned attempt = 0; attempt < 128; ++attempt) {
        unsigned char random[9];
        if (BCryptGenRandom(NULL, random, sizeof(random), BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
            return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_GEN_FAILURE};
        static const wchar_t hex[] = L"0123456789ABCDEF";
        for (size_t i = 0; i < 6; ++i)
            name[i + 2] = hex[random[i] & 15];
        for (size_t i = 0; i < 3; ++i)
            name[i + 9] = hex[random[i + 6] & 15];
        if (CompareStringOrdinal(name, -1, destination, -1, TRUE) == CSTR_EQUAL)
            continue;

        handle->file = CreateFileW(handle->temporary, GENERIC_WRITE, 0, NULL, CREATE_NEW,
                                   FILE_ATTRIBUTE_NORMAL, NULL);
        if (handle->file != INVALID_HANDLE_VALUE)
            return ok;
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_EXISTS && error != ERROR_ALREADY_EXISTS)
            return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, (int)error};
    }
    return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_FILE_EXISTS};
}

atomicwrite_result atomicwrite_begin(const char *destination, atomicwrite_mode mode,
                                     atomicwrite_handle **out)
{
    if (!out)
        return invalid_argument;
    *out = NULL;
    if (!destination || (mode != ATOMICWRITE_REPLACE && mode != ATOMICWRITE_CREATE_NEW))
        return invalid_argument;

    atomicwrite_handle *handle = malloc(sizeof(*handle));
    if (!handle)
        return (atomicwrite_result){ATOMICWRITE_OPEN_FAILED, ERROR_NOT_ENOUGH_MEMORY};
    *handle = (atomicwrite_handle){.file = INVALID_HANDLE_VALUE, .mode = mode};
    atomicwrite_result result = resolve_destination(destination, &handle->destination);
    if (result.status == ATOMICWRITE_OK)
        result = create_temporary(handle);
    if (result.status != ATOMICWRITE_OK) {
        /* A failed creation did not acquire ownership of the candidate name. */
        free(handle->temporary);
        free(handle->destination);
        free(handle);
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
    if (!data && size)
        return invalid_argument;
    const int64_t limit = rewrite ? handle->length : INT64_MAX - handle->length;
    if (size > (uintmax_t)limit)
        return range_error;
    if (!size)
        return ok;

    const LARGE_INTEGER offset = {.QuadPart = rewrite ? 0 : handle->length};
    if (!SetFilePointerEx(handle->file, offset, NULL, FILE_BEGIN)) {
        handle->writable = false;
        return system_error(ATOMICWRITE_WRITE_FAILED);
    }
    const unsigned char *bytes = data;
    size_t remaining = size;
    while (remaining) {
        const DWORD chunk = remaining > INT_MAX ? INT_MAX : (DWORD)remaining;
        DWORD written;
        if (!WriteFile(handle->file, bytes, chunk, &written, NULL)) {
            handle->writable = false;
            return system_error(ATOMICWRITE_WRITE_FAILED);
        }
        if (!written) {
            handle->writable = false;
            return (atomicwrite_result){ATOMICWRITE_WRITE_FAILED, ERROR_WRITE_FAULT};
        }
        bytes += written;
        remaining -= written;
    }
    if (!rewrite)
        handle->length += (int64_t)size;
    return ok;
}

atomicwrite_result atomicwrite_append(atomicwrite_handle *handle, const void *data, size_t size)
{
    return write_bytes(handle, data, size, false);
}

atomicwrite_result atomicwrite_rewrite_prefix(atomicwrite_handle *handle, const void *data,
                                              size_t size)
{
    return write_bytes(handle, data, size, true);
}

atomicwrite_result atomicwrite_preserve_permissions(atomicwrite_handle *handle)
{
    /* The temporary file already inherits the parent directory's rules. */
    return handle && handle->writable ? ok : invalid_state;
}

atomicwrite_result atomicwrite_commit(atomicwrite_handle *handle)
{
    if (!handle || !handle->writable)
        return invalid_state;
    handle->writable = false;
    if (!FlushFileBuffers(handle->file))
        return system_error(ATOMICWRITE_SYNC_FAILED);
    if (!close_file(handle))
        return system_error(ATOMICWRITE_CLOSE_FAILED);

    /* Both paths have the same parent. With no COPY_ALLOWED this must be a rename. */
    const DWORD flags = handle->mode == ATOMICWRITE_REPLACE ? MOVEFILE_REPLACE_EXISTING : 0;
    if (!MoveFileExW(handle->temporary, handle->destination, flags)) {
        const DWORD error = GetLastError();
        if (handle->mode == ATOMICWRITE_CREATE_NEW) {
            if (error == ERROR_ALREADY_EXISTS || error == ERROR_FILE_EXISTS)
                return (atomicwrite_result){ATOMICWRITE_CONFLICT, (int)error};
            if (error == ERROR_NOT_SUPPORTED || error == ERROR_INVALID_FUNCTION ||
                error == ERROR_CALL_NOT_IMPLEMENTED)
                return (atomicwrite_result){ATOMICWRITE_EXCLUSIVE_UNSUPPORTED, (int)error};
        }
        return (atomicwrite_result){ATOMICWRITE_PUBLISH_FAILED, (int)error};
    }

    free(handle->temporary);
    handle->temporary = NULL;
    return ok;
}

atomicwrite_result atomicwrite_cancel(atomicwrite_handle *handle)
{
    if (!handle)
        return ok;
    handle->writable = false;
    if (!close_file(handle))
        return system_error(ATOMICWRITE_CLEANUP_FAILED);
    if (handle->temporary && !DeleteFileW(handle->temporary)) {
        const DWORD error = GetLastError();
        if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND)
            return (atomicwrite_result){ATOMICWRITE_CLEANUP_FAILED, (int)error};
    }
    free(handle->temporary);
    handle->temporary = NULL;
    return ok;
}

atomicwrite_result atomicwrite_free(atomicwrite_handle *handle)
{
    const atomicwrite_result result = atomicwrite_cancel(handle);
    if (handle) {
        free(handle->temporary);
        free(handle->destination);
        free(handle);
    }
    return result;
}
