#include <atomicwrite/atomicwrite.h>

#include <stdio.h>
#include <string.h>

int main(void)
{
    const char *path = "c99-output";
    atomicwrite_handle *file;
    if (atomicwrite_begin(path, ATOMICWRITE_REPLACE, &file).status != ATOMICWRITE_OK)
        return 1;
    const char expected[] = "C99";
    const int saved = atomicwrite_append(file, expected, sizeof(expected)).status == ATOMICWRITE_OK &&
                      atomicwrite_commit(file).status == ATOMICWRITE_OK;
    if (atomicwrite_free(file).status != ATOMICWRITE_OK || !saved)
        return 1;

    FILE *input = fopen(path, "rb");
    if (!input)
        return 1;
    char actual[sizeof(expected)];
    const int matches = fread(actual, 1, sizeof(actual), input) == sizeof(actual) &&
                        memcmp(actual, expected, sizeof(actual)) == 0 && fgetc(input) == EOF;
    const int closed = fclose(input);
    const int removed = remove(path);
    return matches && closed == 0 && removed == 0 ? 0 : 1;
}
