#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 스크립트 brush(TerrainBrush)가 지형에 제대로 붙지 않은 까닭이다(Docs/Design/Terrain 18.9절).
// PaintLayerMissing이 아니면 그 brush는 지형을 바꾸지 않는다.
enum class TerrainScriptBrushProblem : uint8 {
    // 문제가 없다.
    None,
    // 지형이나 edit layer가 비었다.
    Unbound,
    // 지형이 World에 없다. 지웠거나 그 레벨이 로드되지 않았다.
    TerrainMissing,
    // brush가 지형의 주인 Actor와 다른 레벨에 있다.
    OtherLevel,
    // 지형에 그 edit layer가 없다.
    LayerMissing,
    // 그 종류의 edit layer는 brush를 받지 않는다(TerrainEditLayer::SupportsScriptBrushes).
    LayerRefusesBrushes,
    // 바꿀 칠 layer 하나가 지형에 없거나 정의 에셋이 없다. 그 칠 layer만 건너뛴다.
    PaintLayerMissing
};

// 다른 곳에 붙여서 고칠 수 있는 문제인지다.
constexpr bool IsTerrainScriptBrushBindingProblem(TerrainScriptBrushProblem problem) noexcept {
    return problem != TerrainScriptBrushProblem::None &&
           problem != TerrainScriptBrushProblem::PaintLayerMissing;
}

// 로그에 쓰는 까닭이다. None이면 빈 글이다. 예:
//   Log::Warning(LogMine, "The brush does nothing: {Reason}",
//                TerrainScriptBrushProblemReason(problem));
ROCKS_TERRAINTOOLS_API StringView
TerrainScriptBrushProblemReason(TerrainScriptBrushProblem problem) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
