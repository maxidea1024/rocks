/* Rocks glue for md4c (Docs/Design/UiToolkit/28-Markdown.ko.md section 28.1). It compiles the
   parser and the HTML entity table once, routes every malloc, realloc and free through the Rocks
   hooks below, and exposes the entity lookup through a C function with a Rocks name (entity.h has
   no extern "C" guard and an unprefixed global name, so entity_lookup is renamed as well). The
   module that links Md4c defines the hooks over the Rocks library heap (UiFramework). The standard
   headers are included first so that the macros only rename the calls inside the implementation,
   not the library declarations. */
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* md4c calls exit(1) from its internal assertion macro when DEBUG is defined (md4c.c 84-92), and
   reads UTF-8 only when MD4C_USE_UTF8 is set. */
#undef DEBUG
#define MD4C_USE_UTF8 1

void* RocksMd4cMalloc(size_t size);
void* RocksMd4cRealloc(void* memory, size_t size);
void RocksMd4cFree(void* memory);

/* Looks up a named HTML entity. The key is the whole entity text including '&' and ';'
   ("&copy;" — entity.c compares the table names, which carry both, with strncmp). Writes up to two
   code points and returns how many (0 when the name is unknown). Declared again in
   UiFramework/Private/Text/Markdown/RocksMd4c.h; change both together. */
int RocksMd4cLookupEntity(const char* name, size_t nameSize, unsigned* codePoints);

#define malloc RocksMd4cMalloc
#define realloc RocksMd4cRealloc
#define free RocksMd4cFree
#define entity_lookup RocksMd4cEntityLookupRaw

#include "md4c-release-0.5.2/entity.c"
#include "md4c-release-0.5.2/md4c.c"

#undef malloc
#undef realloc
#undef free

int RocksMd4cLookupEntity(const char* name, size_t nameSize, unsigned* codePoints) {
    const ENTITY* entity = entity_lookup(name, nameSize);
    if (entity == NULL) {
        return 0;
    }

    codePoints[0] = entity->codepoints[0];
    codePoints[1] = entity->codepoints[1];
    return entity->codepoints[1] != 0 ? 2 : 1;
}
