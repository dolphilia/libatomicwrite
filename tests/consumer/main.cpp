#include <atomicwrite/atomicwrite.h>

#include <cstdio>
#include <cstring>

int main()
{
    const char *path = "cpp-output";
    atomicwrite_handle *file = nullptr;
    if (atomicwrite_begin(path, ATOMICWRITE_REPLACE, &file).status != ATOMICWRITE_OK)
        return 1;
    const char expected[] = "C++";
    const bool saved = atomicwrite_append(file, expected, sizeof(expected)).status == ATOMICWRITE_OK &&
                       atomicwrite_commit(file).status == ATOMICWRITE_OK;
    if (atomicwrite_free(file).status != ATOMICWRITE_OK || !saved)
        return 1;

    std::FILE *input = std::fopen(path, "rb");
    if (!input)
        return 1;
    char actual[sizeof(expected)];
    const bool matches = std::fread(actual, 1, sizeof(actual), input) == sizeof(actual) &&
                         std::memcmp(actual, expected, sizeof(actual)) == 0 && std::fgetc(input) == EOF;
    const int closed = std::fclose(input);
    const int removed = std::remove(path);
    return matches && closed == 0 && removed == 0 ? 0 : 1;
}
