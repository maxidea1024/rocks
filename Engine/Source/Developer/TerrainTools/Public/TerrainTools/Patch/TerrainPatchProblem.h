#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 지형 패치가 지형에 제대로 붙지 않은 까닭이다(Docs/Design/Terrain 15.8절 — UE
// ULandscapePatchComponent::CheckForErrors). PaintLayerMissing이 아니면 그 패치는 지형을 바꾸지
// 않는다.
enum class TerrainPatchProblem : uint8 {
    // 문제가 없다.
    None,
    // 켜져 있는데 지형이나 edit layer가 비었다.
    Unbound,
    // 가리키는 지형이 World에 없다. 지웠거나 그 레벨이 로드되지 않았다.
    TerrainMissing,
    // edit layer가 다른 지형의 것이다.
    OtherTerrain,
    // 지형에 그 edit layer가 없다.
    LayerMissing,
    // edit layer가 패치 layer가 아니다.
    NotPatchLayer,
    // 지형에 붙었지만 weight 패치 하나의 칠 layer가 지형에 없거나 정의 에셋이 없다. 그 weight
    // 패치만 아무것도 칠하지 않는다. TerrainPatchBinding::Bind로 고치지 못한다.
    PaintLayerMissing
};

// TerrainPatchBinding::Bind가 고칠 수 있는 문제인지다.
constexpr bool IsTerrainPatchBindingProblem(TerrainPatchProblem problem) noexcept {
    return problem != TerrainPatchProblem::None &&
           problem != TerrainPatchProblem::PaintLayerMissing;
}

// 로그에 쓰는 까닭이다. None이면 빈 글이다. 예:
//   Log::Warning(LogMine, "The patch does nothing: {Reason}", TerrainPatchProblemReason(problem));
ROCKS_TERRAINTOOLS_API StringView TerrainPatchProblemReason(TerrainPatchProblem problem) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
