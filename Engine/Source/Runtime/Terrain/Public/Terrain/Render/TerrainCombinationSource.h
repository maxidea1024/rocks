#pragma once

#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Render/TerrainLodMaterialSource.h>

namespace rocks {

class TerrainComponent;
class TerrainProxy;

// component 하나의 조합 머티리얼을 고르는 데 쓰는 필드 값이다(Docs/Design/Terrain 14.7.1절). 모두
// 빌림이고 TerrainCombinations::Build 호출 동안만 산다.
struct TerrainCombinationSource {
    TerrainLodMaterialSource component;
    TerrainLodMaterialSource proxy;
    // component overrideHoleMaterial과 proxy terrainHoleMaterial이다(앞의 것이 먼저).
    AssetId componentHoleMaterial;
    AssetId proxyHoleMaterial;
    Span<const TerrainWeightmapAllocation> allocations;

    // component와 그 주인 proxy의 지금 필드 값이다. 돌려준 값은 두 객체를 빌린 동안만 쓴다.
    ROCKS_TERRAIN_API static TerrainCombinationSource Of(const TerrainComponent& component,
                                                         const TerrainProxy& proxy) noexcept;

    // 구멍 layer를 칠한 component인지다(UE ComponentHasVisibilityPainted).
    ROCKS_TERRAIN_API bool HasHoles() const noexcept;

    // 구멍을 칠한 component에 쓰는 구멍 머티리얼이다. 칠하지 않았거나 정하지 않았으면 null이다.
    ROCKS_TERRAIN_API AssetId HoleMaterial() const noexcept;

    // LOD 0에 그리는 소스 머티리얼이다. layer 조합이 아니라 사용자가 고른 에셋이고, 구멍을 칠했으면
    // 구멍 머티리얼이 먼저다. grass(6.8.2절)와 Polyte 메시(16.5절)가 이것을 쓴다. null이면 엔진
    // 기본 머티리얼로 그리고 grass가 없다.
    ROCKS_TERRAIN_API AssetId SurfaceMaterial() const noexcept;
};

} // namespace rocks
