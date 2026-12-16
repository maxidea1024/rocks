#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// edit layer Clear가 지울 데이터 표지다(Docs/Design/Terrain 5.5절 TN2d2b1 — UE
// ELandscapeToolTargetTypeFlags, ALandscape::ClearEditLayer). 표지는 OR로 합친다.
//
// - Heightmap: 높이를 모두 32768(변화 없음)로.
// - Weightmap: 구멍 layer가 아닌 칠 layer weight 평면(alpha 평면 포함)을 뺀다.
// - Visibility: 구멍 layer weight 평면만 뺀다.
//
// 사용 예:
//   const TerrainEditLayerClearTargets targets =
//       TerrainEditLayerClearTargets::Heightmap | TerrainEditLayerClearTargets::Weightmap;
//   if (HasTerrainEditLayerClearTarget(targets, TerrainEditLayerClearTargets::Weightmap)) { ... }
//
// 에디터 데이터 빌드에만 있다.
enum class TerrainEditLayerClearTargets : uint8 {
    None = 0,
    Heightmap = 1,
    Weightmap = 2,
    Visibility = 4,
};

// 알려진 표지 모두다(범위 검사용).
inline constexpr uint8 TerrainEditLayerClearTargetsMask =
    static_cast<uint8>(static_cast<uint8>(TerrainEditLayerClearTargets::Heightmap) |
                       static_cast<uint8>(TerrainEditLayerClearTargets::Weightmap) |
                       static_cast<uint8>(TerrainEditLayerClearTargets::Visibility));

constexpr TerrainEditLayerClearTargets operator|(TerrainEditLayerClearTargets left,
                                                 TerrainEditLayerClearTargets right) noexcept {
    return static_cast<TerrainEditLayerClearTargets>(static_cast<uint8>(left) |
                                                     static_cast<uint8>(right));
}

// targets에 target의 표지가 하나라도 있는지다.
constexpr bool HasTerrainEditLayerClearTarget(TerrainEditLayerClearTargets targets,
                                              TerrainEditLayerClearTargets target) noexcept {
    return (static_cast<uint8>(targets) & static_cast<uint8>(target)) != 0;
}

// 표지가 하나 이상이고 알려진 표지만 있는지다(Clear 인자 검사).
constexpr bool IsValidTerrainEditLayerClearTargets(TerrainEditLayerClearTargets targets) noexcept {
    const uint8 bits = static_cast<uint8>(targets);
    return bits != 0 && (bits & ~TerrainEditLayerClearTargetsMask) == 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
