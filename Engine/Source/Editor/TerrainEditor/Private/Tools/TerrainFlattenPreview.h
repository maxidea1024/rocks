#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>

namespace rocks {

namespace editor {

class SceneViewElements;

} // namespace editor

// Flatten 도구의 목표 높이를 보이는 격자다(Docs/Design/Terrain 8.9.3절 — UE FLandscapeToolFlatten의
// 미리보기 평면). 장면에 가려지는 선이라 지형이 목표보다 높은 곳에서는 숨는다.
//
// 사용 예:
//   auto drawn = TerrainFlattenPreview::Append({.frame = *target.Frame(), .center = hit.position,
//                                               .brushRadius = 20.0, .height = 1500.0}, elements);
struct TerrainFlattenPreview {
    // 가운데에서 한쪽으로의 칸 수다.
    static constexpr int32 HalfCells = 8;
    static constexpr usize LineCount = 2 * (2 * static_cast<usize>(HalfCells) + 1);

    struct Desc {
        // 지형 정점 좌표에서 World로 가는 변환이다.
        Transform frame;
        // 격자의 가운데(정점 좌표)다. 가장 가까운 정점으로 맞춘다.
        Vec2d center;
        // 붓의 반경(정점)이다. 격자가 이보다 작지 않게 칸을 키운다.
        double brushRadius = 0.0;
        // 목표 높이(World Z)다. 높이 한 단계로 맞춘다.
        double height = 0.0;
    };

    // 한 칸의 quad 수다. 1에서 시작해 두 배씩 커진다.
    static double CellSize(double brushRadius) noexcept;

    // 격자의 선을 더한다. 높이를 정할 수 없는 변환(Z scale 0)이면 아무것도 그리지 않는다. 오류:
    // 할당 실패 OutOfMemory.
    static Result<void> Append(const Desc& desc, editor::SceneViewElements& elements) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
