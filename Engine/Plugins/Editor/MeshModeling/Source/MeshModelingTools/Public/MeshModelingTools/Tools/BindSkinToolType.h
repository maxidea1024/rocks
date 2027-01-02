#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::editor {

// Bind Skin 도구가 본까지의 거리를 재는 법이다(UE ESkinBindingType).
ROCKS_ENUM()
enum class BindSkinToolType : uint8 {
    // 곧은 거리다(MeshBindType::DirectDistance).
    DirectDistance,
    // 메시 안을 지나는 거리다(MeshBindType::GeodesicVoxel).
    GeodesicVoxel
};

} // namespace rocks::editor
