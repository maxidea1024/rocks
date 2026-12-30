#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>

namespace rocks {

// 병합 예약 종류 마커다(Docs/Design/Terrain 2.7절 TN2c2a·5.4절 — UE
// ULandscapeComponent::RequestHeightmapUpdate·RequestWeightmapUpdate, 4.6절 5). 높이를 바꾸는
// 도구는 Heightmap(높이와 법선), 칠은 Weightmap, layer 속성 변경은 둘 다를 예약한다. Collision은
// 높이·weight 병합 없이 충돌 데이터만 다시 만든다(proxy 충돌 mip·기본 물리 재질 변경 — UE
// RecreateCollisionComponents). 높이·weight를 병합한 component는 충돌도 다시 만든다. 마커는 OR로
// 합친다.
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
    Collision = 4,
};

// 알려진 마커 모두다(범위 검사용).
inline constexpr uint8 TerrainMergeKindMask = 7;

// bits가 알려진 마커만 담는지다. 0(None)도 참이다(저장된 값 검사).
constexpr bool IsKnownTerrainMergeKind(uint16 bits) noexcept {
    return (bits & ~static_cast<uint16>(TerrainMergeKindMask)) == 0;
}

constexpr TerrainMergeKind operator|(TerrainMergeKind left, TerrainMergeKind right) noexcept {
    return static_cast<TerrainMergeKind>(static_cast<uint8>(left) | static_cast<uint8>(right));
}

// kinds에 kind의 마커가 하나라도 있는지다.
constexpr bool HasTerrainMergeKind(TerrainMergeKind kinds, TerrainMergeKind kind) noexcept {
    return (static_cast<uint8>(kinds) & static_cast<uint8>(kind)) != 0;
}

// 마커가 하나 이상이고 알려진 마커만 있는지다(RequestMerge 인자 검사).
constexpr bool IsValidTerrainMergeKind(TerrainMergeKind kind) noexcept {
    const uint8 bits = static_cast<uint8>(kind);
    return bits != 0 && (bits & ~TerrainMergeKindMask) == 0;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
