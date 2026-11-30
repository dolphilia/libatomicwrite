#ifndef ATOMICWRITE_TEST_SUPPORT_H
#define ATOMICWRITE_TEST_SUPPORT_H

#include <atomicwrite/atomicwrite.h>

void test_fail(const char *expression, const char *file, int line);
void expect_result(atomicwrite_result result, atomicwrite_status status,
                   const char *expression, const char *file, int line);

#define CHECK(expression) ((expression) ? (void)0 : test_fail(#expression, __FILE__, __LINE__))
#define EXPECT(expression, status) expect_result((expression), (status), #expression, __FILE__, __LINE__)
#define OK(expression) EXPECT((expression), ATOMICWRITE_OK)

void enter_fixture(void);
void leave_fixture(void);
void expect_no_temporary(void);
void expect_absent(const char *path);
void make_file(const char *path, const char *contents);
void expect_file(const char *path, const char *contents);
void expect_bytes(const char *path, const void *contents, size_t length);
void read_exact(int fd, void *buffer, size_t length);

#endif
