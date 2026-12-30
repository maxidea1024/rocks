#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Math/IntVector.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Result.h>
#include <TerrainTools/Patch/TerrainPatchUvMapping.h>
#include <TerrainTools/Patch/TerrainTexturePatchShape.h>

namespace rocks {

class TerrainTexturePatch;
struct Transform;

// 텍스처 패치가 지형 정점 공간에 놓인 자리다(Docs/Design/Terrain 15.5절 — UE
// GetPatchToWorldTransform, GetCoverageWithExtraPixel). 패치는 지형과 같은 기울기로 놓이고 yaw만
// 자기 것이다. 병합과 땅 담기가 함께 써서 담은 texel이 병합이 읽는 자리에 놓인다.
//
// 사용 예:
//   auto placed = TerrainTexturePatchPlacement::Of(patch, frame);
//   if (placed && placed.Value().IsUsable()) {
//       const Vec2d corner = placed.Value().Shape(size).uv.VertexAt(Vec2d(0.5, 0.5) / texels);
//   }
class TerrainTexturePatchPlacement {
public:
    // frame은 지형 정점 공간 → world다. 오류: 회전이 바르지 않거나 유한하지 않은 자리, 크기가 0인
    // 패치는 InvalidArgument.
    static Result<TerrainTexturePatchPlacement> Of(const TerrainTexturePatch& patch,
                                                   const Transform& frame) noexcept;

    // 지형에 넓이를 갖고 놓였는지다. 거짓이면 아무것도 바꾸지 않는다.
    bool IsUsable() const noexcept {
        return local_.IsInvertible();
    }

    // 정점 → world의 X, Y(cm)다.
    const TerrainPatchUvMapping& World() const noexcept {
        return world_;
    }

    // 패치의 world scale이다.
    const Vec3d& Scale() const noexcept {
        return scale_;
    }

    // 해상도가 resolution인 텍스처의 사각형이다. 끝 texel의 가운데가 coverage의 변에 놓이도록 반
    // texel씩 넓다.
    TerrainTexturePatchShape Shape(IntVec2 resolution) const noexcept;

    // patch의 zeroHeightMeaning이 뜻하는 높이다(heightmap 값, 지형의 z 0이 0). 오류: scale이 0인
    // 지형이면 그 오류.
    static Result<double> ZeroHeight(const TerrainTexturePatch& patch,
                                     const Transform& frame) noexcept;

private:
    TerrainPatchUvMapping world_;
    // 정점 → 패치 로컬(cm)이다.
    TerrainPatchUvMapping local_;
    Vec3d scale_;
    Vec2d coverage_;
    double falloff_ = 0.0;
    bool isRectangle_ = true;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
