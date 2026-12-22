#pragma once

#include <Core/Containers/Span.h>
#include <Object/AssetId.h>
#include <Terrain/Render/TerrainPerLodMaterial.h>

namespace rocks {

// 머티리얼을 정하는 한 층(component 또는 proxy)의 값이다(Docs/Design/Terrain 3.10.1절).
// - material: 그 층의 머티리얼(component overrideMaterial, proxy terrainMaterial — 비면 null).
// - perLod: 그 층의 LOD 덮어쓰기. 계산 동안만 빌린다.
struct TerrainLodMaterialSource {
    AssetId material{};
    Span<const TerrainPerLodMaterial> perLod;
};

} // namespace rocks
