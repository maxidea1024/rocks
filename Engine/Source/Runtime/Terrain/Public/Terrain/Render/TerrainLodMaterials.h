#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <Terrain/Render/TerrainLodMaterialSource.h>

namespace rocks {

// 지형 component가 그릴 머티리얼 목록과 LOD마다 그 번호다(Docs/Design/Terrain 3.10.1절 — UE
// ULandscapeComponent::UpdateMaterialInstances_Internal, L/Private/LandscapeEdit.cpp:659–697).
// RenderTerrainScene::AddComponent의 materials와 desc.lodToMaterial로 간다. null id는 엔진 기본
// 머티리얼이다.
//
// LOD n의 머티리얼은 component LOD 덮어쓰기 → component 머티리얼 → proxy LOD 덮어쓰기 → proxy
// 머티리얼 → null 순서다. LOD 0만 덮어썼으면 덮어쓰지 않은 뒤 LOD도 LOD 0의 머티리얼이다. 번호는
// 줄지 않는다(A, B, A → 0, 1, 1).
//
// 사용 예:
//   TerrainLodMaterials materials(allocator);
//   if (auto built = materials.Build(componentSource, proxySource, lod.lastLodIndex + 1); !built) {
//       return built;
//   }
struct TerrainLodMaterials {
    explicit TerrainLodMaterials(Allocator& allocator) noexcept
        : materials(allocator), lodToMaterial(allocator) {
    }

    Array<AssetId> materials;
    Array<uint8> lodToMaterial;

    // LOD 하나의 머티리얼이다(위 순서). lodIndex가 음수면 LOD 덮어쓰기를 보지 않는다(UE
    // GetLandscapeMaterial의 INDEX_NONE).
    ROCKS_TERRAIN_API static AssetId MaterialFor(const TerrainLodMaterialSource& component,
                                                 const TerrainLodMaterialSource& proxy,
                                                 int32 lodIndex) noexcept;

    // 두 목록을 새로 채운다(먼저 비운다). 오류: lodCount가 1보다 작음 InvalidArgument, 할당 실패
    // OutOfMemory(둘 다 목록은 빈다).
    ROCKS_TERRAIN_API Result<void> Build(const TerrainLodMaterialSource& component,
                                         const TerrainLodMaterialSource& proxy,
                                         int32 lodCount) noexcept;
};

} // namespace rocks
