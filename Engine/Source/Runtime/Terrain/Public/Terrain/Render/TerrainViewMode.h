#pragma once

#include <Base/Types.h>

namespace rocks {

// 편집 화면의 지형 보기 모드다(Docs/Design/Terrain 7.8절 — UE ELandscapeViewMode). 편집 view의 모든
// 지형에 적용된다. 번호는 UE와 같고 1은 없다. 콘솔 변수 terrain.debug_view_mode의 값이다.
enum class TerrainViewMode : int32 {
    // 원래 머티리얼이다.
    Normal = 0,
    // 칠 layer 셋까지의 weight를 빨강, 초록, 파랑으로 본다. 편집 모드에서만 보인다.
    LayerDebug = 2,
    // component마다 칠 layer 수를 색으로 본다.
    LayerDensity = 3,
    // component마다 쓰는 칠 layer를 그 layer의 표시 색 줄무늬로 본다.
    LayerUsage = 4,
    // LOD마다 다른 색이다.
    Lod = 5,
    // 원래 머티리얼 위에 삼각형 모서리를 덧그린다.
    WireframeOnTop = 6,
    // 고른 edit layer가 지형을 바꾼 곳을 본다. 편집 모드에서만 보인다.
    LayerContribution = 7,
};

// 지형 편집 모드에서만 보이는 보기인지다(UE IsLandscapeViewModeExclusiveToEditorMode).
constexpr bool IsEditModeOnly(TerrainViewMode mode) noexcept {
    return mode == TerrainViewMode::LayerDebug || mode == TerrainViewMode::LayerContribution;
}

} // namespace rocks
