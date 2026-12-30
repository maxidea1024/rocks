#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 주인 root의 transform이 owner일 때 region root가 있어야 할 자리다(UE ULandscapeInfo::
// FixupProxiesTransform). 등록이 double 값을 정확히 견주므로 모두 이 식을 쓴다.
inline Transform TerrainRegionPlace(const Transform& owner, IntVec2 ownerSectionBase,
                                    IntVec2 regionSectionBase) noexcept {
    const Vec3d local(static_cast<double>(regionSectionBase.x - ownerSectionBase.x),
                      static_cast<double>(regionSectionBase.y - ownerSectionBase.y), 0.0);
    return Transform(owner.rotation, owner.TransformPoint(local), owner.scale);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
