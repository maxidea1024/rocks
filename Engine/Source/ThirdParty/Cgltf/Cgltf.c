#include <stdio.h>
#include <string.h>

// The importer provides buffer bytes directly and never invokes the default file reader.
// Keep the upstream entry point compilable on supported CRTs without suppressing warnings.
static FILE* RocksCgltfOpen(const char* path, const char* mode) {
#if defined(_WIN32)
    FILE* file = NULL;
    return fopen_s(&file, path, mode) == 0 ? file : NULL;
#else
    return fopen(path, mode);
#endif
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
