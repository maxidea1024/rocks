#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/IntVector.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>
#include <TerrainTools/Region/TerrainRegionFrame.h>
#include <TerrainTools/Region/TerrainRegionHeightFit.h>

namespace rocks {

struct TerrainRegionClip;

namespace editor {

class SceneViewElements;

} // namespace editor

// 영역 상자와 붙일 높이의 그림이다(Docs/Design/Terrain 8.9.7절 — UE ALandscapeGizmoActiveActor의
// 그리기). 상자의 모서리는 흰 선, 천장 가운데에서 X는 빨간 선, Y는 초록 선이고 땅에 가려지지
// 않는다. 붙일 높이는 땅에 가려지는 선 격자다.
//
// 사용 예:
//   auto drawn = TerrainRegionPreview::Append({.frame = frame, .toWorld = space.toWorld,
//                                              .clip = clip.Get()}, elements);
struct TerrainRegionPreview {
    // 격자 한 변의 칸 수는 이것을 넘지 않는다.
    static constexpr int32 MaxCells = 64;

    struct Desc {
        TerrainRegionFrame frame;
        // 지형 정점 좌표에서 World로 가는 변환이다.
        Transform toWorld;
        // null이면 상자만 그린다.
        const TerrainRegionClip* clip = nullptr;
        TerrainRegionHeightFit heights;
    };

    // samples로 나눈 복사본의 격자 점 수다. 한 변에 1 이상이고, 모자라면 샘플마다 하나다.
    static IntVec2 GridPoints(IntVec2 samples) noexcept;

    // 오류: 할당 실패 OutOfMemory.
    static Result<void> Append(const Desc& desc, editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
