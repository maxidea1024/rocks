#pragma once

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector2.h>
#include <Meta/Annotations.h>

namespace rocks {

// 텍스처 패치가 텍스처를 놓는 방법이다(Docs/Design/Terrain 15.5절 — UE
// FLandscapeTexturePatchTextureTransform). 기본값은 텍스처 하나가 패치의 사각형에 꼭 맞는다.
// 텍스처는 되풀이된다.
//
// 사용 예(10 m마다 되풀이하고 패치를 옮겨도 무늬는 그대로):
//   TerrainPatchTextureTransform transform;
//   transform.useWorldUnitTiling = true;
//   transform.useWorldPosition = true;
//   transform.scale = Vec2d(1000.0, 1000.0);
ROCKS_STRUCT()
struct TerrainPatchTextureTransform {
    ROCKS_GENERATED_BODY()

    // 수들이 모두 유한한지다.
    bool IsFinite() const noexcept {
        return scale.IsFinite() && offset.IsFinite() && math::IsFinite(rotation);
    }

    ROCKS_PROPERTY(Edit, Category = "Texture Transform", DisplayName = "Use World Unit Tiling",
                   Help = "If true, the scale is the size of the texture in world units (1000 = "
                          "the texture repeats every 10 meters). If false, it is relative to the "
                          "size of the patch.")
    bool useWorldUnitTiling = false;

    ROCKS_PROPERTY(Edit, Category = "Texture Transform",
                   DisplayName = "Use World Position Sampling",
                   Help = "If true, the texture is placed around the world origin and stays there "
                          "when the patch moves. If false, it moves with the patch.")
    bool useWorldPosition = false;

    ROCKS_PROPERTY(Edit, Category = "Texture Transform",
                   Help = "Size of the texture. A relative scale of 2 makes the texture twice as "
                          "large as the patch.")
    Vec2d scale = Vec2d(1.0, 1.0);

    ROCKS_PROPERTY(Edit, Category = "Texture Transform", Min = 0, Max = 360, Units = "Degrees",
                   Help = "Rotation of the texture.")
    float rotation = 0.0f;

    ROCKS_PROPERTY(Edit, Category = "Texture Transform",
                   Help = "Offset of the texture: from 0 to 1 across the texture, or in world "
                          "units when both world options are on.")
    Vec2d offset;
};

} // namespace rocks
