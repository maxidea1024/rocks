#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

namespace editor {

class SceneViewElements;

} // namespace editor

// Mirror 도구의 선 위에 선 평면이다(Docs/Design/Terrain 8.9.7절 — UE FLandscapeToolMirror::Render).
// 초록 테두리와 격자 선이고, 장면에 가려진다.
//
// 사용 예:
//   auto drawn = TerrainMirrorPreview::Append({.frame = *target.Frame(), .splitsX = true,
//                                              .line = 63.0, .from = 0.0, .to = 126.0,
//                                              .ground = 12.5}, elements);
struct TerrainMirrorPreview {
    // 격자 한 칸의 quad 수다.
    static constexpr double CellQuads = 20.0;
    // 평면이 땅에서 위와 아래로 가는 로컬 높이다.
    static constexpr double HalfHeight = 100.0;
    // 한 방향의 칸 수는 이것을 넘지 않는다. 아주 큰 지형에서는 칸이 커진다.
    static constexpr int32 MaxCells = 256;

    struct Desc {
        // 지형 정점 좌표에서 World로 가는 변환이다.
        Transform frame;
        // 선이 X에 수직인지다. 아니면 Y에 수직이다.
        bool splitsX = true;
        // 선의 자리(나누는 축의 정점 좌표)다.
        double line = 0.0;
        // 선을 따라간 두 끝(다른 축의 정점 좌표)이다.
        double from = 0.0;
        double to = 0.0;
        // 평면 가운데의 로컬 높이다.
        double ground = 0.0;
    };

    // 선을 따라간 칸 수다. 1 이상이다.
    static int32 Columns(const Desc& desc) noexcept;
    // 높이의 칸 수다. 칸이 화면에서 정사각형에 가깝도록 Z와 X의 scale을 본다. 2 이상의 짝수라 땅의
    // 높이에 늘 선이 있다.
    static int32 Rows(const Desc& desc) noexcept;

    // 평면의 선을 더한다. 오류: 할당 실패 OutOfMemory.
    static Result<void> Append(const Desc& desc, editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
