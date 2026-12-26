// 지형의 component가 있는 칸(Docs/Design/Terrain 8.9.8절).
#include "TerrainComponentCells.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Optional.h>
#include <Object/ObjectHandle.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>

namespace rocks {

bool ReadTerrainComponentKeys(const TerrainInfo& info, Array<IntVec2>& keys) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    auto listed = info.ComponentsInRowMajorOrder(components);
    if (listed) {
        listed = keys.TryReserve(components.Size());
    }

    for (usize index = 0; listed && index < components.Size(); ++index) {
        if (const Optional<IntVec2> key = info.ComponentKey(components[index])) {
            listed = keys.TryPushBack(*key);
        }
    }

    if (!listed) {
        Log::Warning(LogTerrainEditor, "The terrain components could not be listed: {Error}",
                     ErrorCodeName(listed.Error()));
    }

    return listed.IsOk();
}

IntRect TerrainComponentVertices(IntVec2 key, int32 quads) noexcept {
    const IntVec2 min(key.x * quads, key.y * quads);
    return IntRect(min, IntVec2(min.x + quads + 1, min.y + quads + 1));
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
