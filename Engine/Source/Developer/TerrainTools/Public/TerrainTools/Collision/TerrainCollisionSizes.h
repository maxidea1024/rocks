#pragma once

#include <Base/Types.h>

namespace rocks {

// 충돌 형상 크기다(Docs/Design/Terrain 4.6절 4 — UE FCollisionSize, LandscapeEdit.cpp:1476–1482와
// CollisionScale, :1730). TerrainCollisionBuild::Sizes가 proxy mip 값에서 만든다.
//
// - collisionMipLevel·simpleCollisionMipLevel: [0, CeilLogTwo(SSQ + 1) − 1]로 clamp한 mip이다.
// - collisionSizeQuads: NS × (((SSQ + 1) >> collisionMipLevel) − 1)이다.
// - simpleCollisionSizeQuads: simpleCollisionMipLevel > collisionMipLevel이면 같은 식이고
//   아니면 0(단순 형상을 따로 두지 않음)이다.
// - collisionScale: float(componentSizeQuads) / float(collisionSizeQuads)다.
//
// 사용 예(63 quad subsection 둘, mip 2):
//   const TerrainCollisionSizes sizes = TerrainCollisionBuild::Sizes(texels, 2, 0);
//   // sizes.collisionSizeQuads == 30, sizes.collisionScale == 126.0f / 30.0f
struct TerrainCollisionSizes {
    int32 collisionMipLevel = 0;
    int32 simpleCollisionMipLevel = 0;
    int32 collisionSizeQuads = 0;
    int32 simpleCollisionSizeQuads = 0;
    float collisionScale = 1.0f;

    bool operator==(const TerrainCollisionSizes&) const noexcept = default;
};

} // namespace rocks
