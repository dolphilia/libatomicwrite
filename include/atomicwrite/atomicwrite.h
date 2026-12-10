#ifndef ATOMICWRITE_ATOMICWRITE_H
#define ATOMICWRITE_ATOMICWRITE_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct atomicwrite_handle atomicwrite_handle;

typedef enum atomicwrite_mode {
    ATOMICWRITE_REPLACE,
    ATOMICWRITE_CREATE_NEW
} atomicwrite_mode;

typedef enum atomicwrite_status {
    ATOMICWRITE_OK = 0,
    ATOMICWRITE_INVALID_ARGUMENT,
    ATOMICWRITE_INVALID_STATE,
    ATOMICWRITE_RANGE_ERROR,
    ATOMICWRITE_OPEN_FAILED,
    ATOMICWRITE_WRITE_FAILED,
    ATOMICWRITE_SYNC_FAILED,
    ATOMICWRITE_CLOSE_FAILED,
    ATOMICWRITE_CONFLICT,
    ATOMICWRITE_EXCLUSIVE_UNSUPPORTED,
    ATOMICWRITE_PUBLISH_FAILED,
    ATOMICWRITE_CLEANUP_FAILED,
    ATOMICWRITE_PUBLISHED_CLEANUP_FAILED
} atomicwrite_status;

typedef struct atomicwrite_result {
    atomicwrite_status status;
    /* errno on macOS/Linux, GetLastError on Windows, or zero without an OS error. */
    int os_error;
} atomicwrite_result;

/*
 * Create a temporary file in the destination's parent directory. On success,
 * the caller owns *out and must eventually call atomicwrite_free, even after
 * a successful commit or cancel. On failure, *out is set to NULL when out is
 * non-NULL. The destination string is needed only for this call. Windows
 * interprets the string as UTF-8 and requires the parent path to stay stable
 * until free. On macOS/Linux, the parent path must stay stable during begin.
 * Leave the temporary entry to the library for the lifetime of the handle.
 *
 * Calls on a single handle must be serialized by the caller. Separate
 * handles may be used concurrently.
 */
atomicwrite_result atomicwrite_begin(const char *destination, atomicwrite_mode mode,
                                     atomicwrite_handle **out);

/*
 * Append bytes or replace the first size bytes already written. Rewriting
 * preserves file length and the next append position. data may be NULL when
 * size is zero. Argument/range errors leave the handle usable. Any write
 * failure makes the handle non-committable; cancel or free it and begin again.
 */
atomicwrite_result atomicwrite_append(atomicwrite_handle *handle,
                                      const void *data, size_t size);
atomicwrite_result atomicwrite_rewrite_prefix(atomicwrite_handle *handle,
                                              const void *data, size_t size);

/*
 * Give the temporary file the permission bits of the regular file now at the
 * destination, so that replacing it keeps them. Call before commit. Without a
 * regular file there, nothing changes. On Windows this does nothing, and the
 * parent directory's inherited rules still apply. Owner, ACLs and extended
 * attributes are not copied. A failure reports WRITE_FAILED and leaves the
 * handle usable.
 */
atomicwrite_result atomicwrite_preserve_permissions(atomicwrite_handle *handle);

/*
 * Sync and close the temporary file, then publish it. CREATE_NEW uses one
 * exclusive OS operation and reports CONFLICT if the destination exists, or
 * EXCLUSIVE_UNSUPPORTED if the volume cannot provide exclusive publication.
 * OK and PUBLISHED_CLEANUP_FAILED both mean publication succeeded. On Linux,
 * the latter can also report a failed parent-directory sync.
 * A successful commit does not guarantee persistence across power loss.
 * Every commit attempt on an open handle is terminal, including on failure.
 * After a commit attempt, the only allowed operations are cancel and free.
 */
atomicwrite_result atomicwrite_commit(atomicwrite_handle *handle);

/*
 * Discard an unpublished temporary file. Cancel never removes the destination.
 * Cancel retains the handle and can be repeated, including after publication.
 * If removal fails, cancel or free can retry it. Free also performs cleanup,
 * reports its result, and releases the handle even if cleanup fails.
 * Cancel and free both accept NULL as a no-op.
 */
atomicwrite_result atomicwrite_cancel(atomicwrite_handle *handle);
atomicwrite_result atomicwrite_free(atomicwrite_handle *handle);

#ifdef __cplusplus
}
#endif

#endif
