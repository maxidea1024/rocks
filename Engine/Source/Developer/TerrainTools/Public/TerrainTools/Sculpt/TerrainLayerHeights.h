#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Sculpt/TerrainHeightGrid.h>

namespace rocks {

class TerrainWorldEdit;

// 도구 식이 고칠 edit layer 하나의 높이다(Docs/Design/Terrain 8.9.2절 — UE
// FLandscapeEditLayerStackDataCache). 사각형을 읽어 격자로 주고, 값이 바뀐 정점만 layer에 쓴다.
//
// 합성(combined)이면 격자는 맨 아래 layer부터 이 layer까지 섞은 높이다. 쓸 때 아래 layer들의
// 몫을 빼므로, 다시 합치면 고친 높이가 된다. 아니면 격자는 이 layer의 값 그대로다.
//
// component가 없는 칸은 이웃에서 이어 받은 높이로 채운다. 식이 지형 끝에서 낭떠러지를 보지 않게
// 하는 값이고 쓰지는 않는다.
//
// 사용 예:
//   auto heights = TerrainLayerHeights::Read(edit, layerGuid, rect, true);
//   if (heights) {
//       TerrainSculpt::Flatten(brush, strength, rule, target, heights.Value().Grid());
//       auto changed = heights.Value().Write(edit);
//   }
//
// 수명: 값이다. Read와 Write에 같은 edit를 준다(계약).
class ROCKS_TERRAINTOOLS_API TerrainLayerHeights final {
public:
    // edit가 빌린 component에서 읽는다. rect는 지형보다 커도 된다. 오류: edit에 없는 layer나 빈
    // rect는 InvalidArgument, 합칠 수 없는 layer 값은 TerrainEditData::ReadCombinedHeights의 오류,
    // 할당 실패 OutOfMemory.
    static Result<TerrainLayerHeights> Read(const TerrainWorldEdit& edit, const Guid& layerGuid,
                                            const IntRect& rect, bool isCombined) noexcept;

    TerrainHeightGrid& Grid() noexcept {
        return grid_;
    }

    const TerrainHeightGrid& Grid() const noexcept {
        return grid_;
    }

    // Grid의 모든 값이다(행 우선).
    Span<uint16> SampleValues() noexcept {
        return grid_.heights.View();
    }

    // 읽은 때의 값이다. Grid를 고친 뒤에도 그대로다. rect 안의 정점이어야 한다(계약).
    uint16 Before(int32 x, int32 y) const noexcept {
        return original_[grid_.IndexOf(x, y)];
    }

    // rect에 component가 없는 정점이 있는지다.
    bool HasGaps() const noexcept {
        return hasGaps_;
    }

    // 읽은 뒤 달라진 정점을 쓴다. 결과는 달라진 정점의 사각형(max는 들지 않는다)이고, 없으면 비어
    // 있으며 edit에 아무것도 쓰지 않는다. 오류는 TerrainEditData::WriteHeights의 오류와 할당
    // 실패이고, 실패하면 layer는 그대로다.
    Result<IntRect> Write(TerrainWorldEdit& edit) const noexcept;

private:
    TerrainLayerHeights() noexcept = default;

    Guid layerGuid_{};
    usize layerIndex_ = 0;
    bool isCombined_ = false;
    // component가 없는 정점이 있다.
    bool hasGaps_ = false;
    TerrainHeightGrid grid_;
    // 읽은 때의 값이다.
    Array<uint16> original_{TerrainAllocator()};
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
