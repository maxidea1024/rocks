#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/TerrainAllocator.h>

namespace rocks {

class TerrainWorldEdit;

// 도구가 고칠 칠 layer 하나의 weight다(Docs/Design/Terrain 8.9.7절). 높이의 TerrainLayerHeights와
// 같은 일을 한다: 사각형을 읽어 주고, 값이 바뀐 정점의 사각형만 layer에 쓴다. 다른 칠 layer와
// weight alpha는 건드리지 않는다.
//
// 사용 예:
//   auto weights = TerrainLayerWeights::Read(edit, layerGuid, grass, rect);
//   weights.Value().At(3, 5) = 255;
//   auto changed = weights.Value().Write(edit);
//
// 수명: 값이다. Read와 Write에 같은 edit를 준다(계약).
class TerrainLayerWeights final {
public:
    // rect(max는 들지 않는다)를 읽는다. component가 없는 정점과 칠이 없는 정점은 0이다. 오류: 빈
    // rect는 InvalidArgument, 할당 실패, TerrainEditData::ReadWeights의 오류.
    static Result<TerrainLayerWeights> Read(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                            const AssetId& layerInfo, const IntRect& rect) noexcept;

    // rect 안의 정점이어야 한다(계약).
    uint8& At(int32 x, int32 y) noexcept {
        return weights_[IndexOf(x, y)];
    }

    // Bounds()의 모든 값이다(행 우선).
    Span<uint8> SampleValues() noexcept {
        return weights_.View();
    }
    // 읽은 때의 값이다.
    uint8 Before(int32 x, int32 y) const noexcept {
        return original_[IndexOf(x, y)];
    }

    // 읽은 사각형이다(max는 들지 않는다).
    const IntRect& Bounds() const noexcept {
        return bounds_;
    }

    // component가 없는 정점이 있는지다.
    bool HasGaps() const noexcept {
        return hasGaps_;
    }

    // 읽은 뒤 달라진 정점을 쓴다. 결과는 달라진 정점의 사각형(max는 들지 않는다)이고, 없으면 비어
    // 있으며 아무것도 쓰지 않는다. component가 없는 정점은 세지 않는다. 오류: 할당 실패와
    // TerrainEditData::WriteWeights의 오류이고, 실패하면 layer는 그대로다.
    Result<IntRect> Write(TerrainWorldEdit& edit) const noexcept;

    // vertex를 가진 component를 edit가 빌렸는지다. 칸 경계의 정점은 이웃 칸도 갖는다.
    static bool HasVertex(const TerrainWorldEdit& edit, IntVec2 vertex) noexcept;

private:
    TerrainLayerWeights() noexcept = default;

    usize IndexOf(int32 x, int32 y) const noexcept {
        return static_cast<usize>(y - bounds_.min.y) *
                   static_cast<usize>(bounds_.max.x - bounds_.min.x) +
               static_cast<usize>(x - bounds_.min.x);
    }

    Guid layerGuid_{};
    AssetId layerInfo_;
    IntRect bounds_;
    bool hasGaps_ = false;
    // 행 우선이다.
    Array<uint8> weights_{TerrainAllocator()};
    Array<uint8> original_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
