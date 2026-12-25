#include <stdio.h>
#include <string.h>

// The importer provides buffer bytes directly and never invokes the default file reader.
// The upstream reader reports cgltf_result_file_not_found when the open fails, so this keeps it
// compilable on every CRT and guarantees that the library never touches the file system.
static FILE* RocksCgltfOpen(const char* path, const char* mode) {
    (void)path;
    (void)mode;
    return NULL;
}

// Preserve the C string functions' padding and termination semantics.
static char* RocksCgltfCopyBounded(char* destination, const char* source, size_t count) {
    size_t index = 0;
    while (index < count && source[index] != '\0') {
        destination[index] = source[index];
        ++index;
    }
    while (index < count) {
        destination[index++] = '\0';
    }
    return destination;
}

static char* RocksCgltfCopy(char* destination, const char* source) {
    const size_t length = strlen(source) + 1;
    return (char*)memcpy(destination, source, length);
}

#define fopen RocksCgltfOpen
#define strncpy RocksCgltfCopyBounded
#define strcpy RocksCgltfCopy
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
