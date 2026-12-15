#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 병합 예약 종류 표지다(Docs/Design/Terrain 2.7절 TN2c2a·5.4절 — UE
// ULandscapeComponent::RequestHeightmapUpdate·RequestWeightmapUpdate). 높이를 바꾸는 도구는
// Heightmap(높이와 법선), 칠은 Weightmap, layer 속성 변경은 둘 다를 예약한다. 표지는 OR로 합친다.
//
// 사용 예:
//   const TerrainMergeKind both = TerrainMergeKind::Heightmap | TerrainMergeKind::Weightmap;
//   if (HasTerrainMergeKind(batch.full, TerrainMergeKind::Heightmap)) { ... }
//
// 에디터 데이터 빌드에만 있다.
enum class TerrainMergeKind : uint8 {
    None = 0,
    Heightmap = 1,
    Weightmap = 2,
};

// 알려진 표지 모두다(범위 검사용).
inline constexpr uint8 TerrainMergeKindMask = 3;

constexpr TerrainMergeKind operator|(TerrainMergeKind left, TerrainMergeKind right) noexcept {
    return static_cast<TerrainMergeKind>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

// kinds에 kind의 표지가 하나라도 있는지다.
constexpr bool HasTerrainMergeKind(TerrainMergeKind kinds, TerrainMergeKind kind) noexcept {
    return (static_cast<uint8>(kinds) & static_cast<uint8>(kind)) != 0;
}

// 표지가 하나 이상이고 알려진 표지만 있는지다(RequestMerge 인자 검사).
constexpr bool IsValidTerrainMergeKind(TerrainMergeKind kind) noexcept {
    const uint8 bits = static_cast<uint8>(kind);
    return bits != 0 && (bits & ~TerrainMergeKindMask) == 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
