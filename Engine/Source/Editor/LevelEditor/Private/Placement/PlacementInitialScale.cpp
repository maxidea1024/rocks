#include "PlacementInitialScale.h"

#include <WorldIntegration/Actors/VirtualTextureVolume.generated.h>
#include <WorldIntegration/Actors/VirtualTextureVolume.h>

namespace rocks::editor {

Vec3d PlacementInitialScale(TypeId type) noexcept {
    // 한 변이 1 cm인 상자라 그대로 놓으면 보이지 않는다(UE
    // UActorFactoryRuntimeVirtualTextureVolume). 범위는 그 뒤 Set Bounds로 맞춘다.
    if (type == ObjectTypeIdOf<VirtualTextureVolume>()) {
        return Vec3d(100.0, 100.0, 1.0);
    }

    return Vec3d::One();
}

} // namespace rocks::editor
