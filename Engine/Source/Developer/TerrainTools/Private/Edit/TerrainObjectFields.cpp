// 객체의 필드 값 옮기기(Docs/Design/Terrain 8.9.8절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainObjectFieldValues.h"
#include "TerrainObjectFields.h"

namespace rocks {

Result<void> TerrainCopyObjectFields(World& world, ObjectHandle source,
                                     ObjectHandle target) noexcept {
    TerrainObjectFieldValues values;
    if (auto captured = values.Capture(world, source, TerrainObjectFieldValues::Fields::Saved);
        !captured) {
        return captured;
    }

    return values.Apply(world, target);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
