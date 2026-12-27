#pragma once

#include <Base/Types.h>

namespace sandbox {

// 편집 표시 장면이 남기는 화면이다(Docs/Design/Terrain 7.8.6절). 남기는 순서이고, 번호가 capture
// 자리다.
enum class TerrainDisplayStage : rocks::uint8 {
    // 편집 표시가 없는 지형이다. 덧그린 화면의 바탕 색을 여기서 읽는다.
    Plain,
    LayerDebug,
    LayerDensity,
    LayerUsage,
    Lod,
    Wireframe,
    Contribution,
    // 선택 영역과 고른 component다.
    Selection,
    Mask,
    MaskInverted,
    // 감쇠가 있는 원형 붓이다.
    Brush,
    // 감쇠가 없고 칠할 수 없는 자리의 원형 붓이다.
    BrushHard,
    // 그림을 한 번 찍는 붓(Alpha)과 되풀이해 깐 붓(Pattern)이다.
    BrushAlpha,
    BrushPattern,
    ComponentBrush,
    // 표시를 켠 채 게임 view로 본 지형이다. Plain과 같아야 한다.
    GameView,
    // 조명을 켠 편집 화면이다. 사람이 보는 그림이고 판정하지 않는다.
    Lit,
    Count,
};

inline constexpr rocks::usize TerrainDisplayStageCount =
    static_cast<rocks::usize>(TerrainDisplayStage::Count);

} // namespace sandbox
