#include <stdio.h>
#include <string.h>

// The importer always provides buffer bytes directly, so the default file reader is never used. Opening a file through it
// fails instead of reading outside the declared import sources.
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
