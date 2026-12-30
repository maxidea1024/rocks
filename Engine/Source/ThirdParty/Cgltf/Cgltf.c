#include <stdio.h>
#include <string.h>

// The importer passes every buffer as bytes (cgltf_parse) and never calls cgltf's default file
// reader. The reader must still compile, so opening always fails: cgltf reports
// cgltf_result_file_not_found instead of reading a file behind the engine's file system.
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

// The fortified macOS headers define the string functions as macros.
#undef fopen
#undef strncpy
#undef strcpy
#define fopen RocksCgltfOpen
#define strncpy RocksCgltfCopyBounded
#define strcpy RocksCgltfCopy
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
