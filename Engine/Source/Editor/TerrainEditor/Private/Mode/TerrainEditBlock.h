#pragma once

#include <Base/Types.h>

namespace rocks {

// 지금 지형 도구를 쓸 수 없는 까닭이다(Docs/Design/Terrain 7.9.4절 — UE ELandscapeEditingState).
enum class TerrainEditBlock : uint8 {
    // 쓸 수 있다.
    None,
    // 열린 레벨이 없다.
    NoLevel,
    // Tryout 중이다.
    Tryout,
    // 레벨에 지형이 없다. New는 쓸 수 있다.
    NoTerrain,
    // 지형의 주인 Terrain Actor가 열려 있지 않다. Select 말고는 쓸 수 없다.
    NoOwner,
    // 지형이 레벨에 놓은 prefab 인스턴스의 것이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
    // 16.45.16절). 레벨이 저장하지 않으므로 Select 말고는 쓸 수 없다.
    PlacedPrefab,

    // 아래는 Sculpt와 Paint 탭의 도구만의 까닭이다(8.9.3절 — UE FEdModeLandscape::CanEditLayer).
    // 경사로와 Mirror는 적용할 때 본다.

    // 고칠 edit layer가 없다.
    NoLayer,
    LayerHidden,
    LayerLocked,
    // spline 도구만 쓰는 layer다.
    LayerSplines,
    // 종류가 직접 고치는 것을 받지 않는다.
    LayerUnsupported,
    // 종류가 스크립트 brush를 받지 않는다. Script Brush 도구만의 까닭이다(18.10.1절).
    LayerRefusesBrushes,
    // spline layer가 숨었거나 잠겼다. Splines 도구만의 까닭이다(8.12.5절). 고른 layer는 상관없다.
    SplinesHidden,
    SplinesLocked,
    // 지형에 칠할 layer가 하나도 없다. 칠하는 도구만의 까닭이다(8.10.3절).
    NoPaintLayer,
    // 고른 칠 layer에 layer info가 없다. 칠하는 도구만의 까닭이다.
    NoLayerInfo,
    // Alpha나 Pattern 붓의 텍스처가 없거나 읽지 못했다(8.9.4절).
    NoBrushImage,
    // 경사로의 점이 둘이 아니거나 같은 자리다(8.9.5절).
    NoRampPoints,
    // Mirror의 선이 지형의 안쪽을 지나지 않는다(8.9.7절).
    NoMirrorLine,
    // 붙일 복사한 영역이 없다. 붙이려 할 때만 본다(8.9.7절).
    NoCopiedRegion,
    // 붓 아래에 구멍을 보일 수 없는 component가 있다. 자리에 달린 까닭이라 누를 때만 본다(8.9.6절).
    NoHoleMaterial
};

// 지형은 있지만 지금 도구가 쓸 수 없는 까닭인지다. 이때 모드는 누름을 받아 두었다가 놓을 때 까닭을
// 보인다. 나머지 까닭의 누름은 넘긴다.
constexpr bool IsTerrainToolBlock(TerrainEditBlock block) noexcept {
    return block >= TerrainEditBlock::NoOwner;
}

// edit layer에 달린 까닭인지다. 패널은 edit layer 목록 아래에 보인다(8.11.3절).
constexpr bool IsTerrainLayerBlock(TerrainEditBlock block) noexcept {
    return block >= TerrainEditBlock::NoLayer && block <= TerrainEditBlock::SplinesLocked;
}

} // namespace rocks
