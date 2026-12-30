#pragma once

#include <Meta/TypeSchema.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainComponentPrepare;

// TerrainChangeSink::AddComponents가 더하는 component 하나다(Docs/Design/Terrain 9.8.3절).
// prepare는 호출 동안 산다.
struct TerrainComponentAdd {
    ObjectHandle actor{};
    TypeId type{};
    TerrainComponentPrepare* prepare = nullptr;
};

} // namespace rocks
