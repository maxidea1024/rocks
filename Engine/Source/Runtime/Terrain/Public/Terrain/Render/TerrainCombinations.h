#pragma once

#include <AssetRuntime/DerivedAsset.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Terrain/Render/TerrainCombinationSource.h>
#include <Terrain/Render/TerrainLodMaterials.h>

namespace rocks {

class NamePool;

// 지형 component 하나가 쓰는 조합 머티리얼들이다(Docs/Design/Terrain 14.7.1절 — UE
// ULandscapeComponent::UpdateMaterialInstances_Internal과 GetCombinationMaterial이 고르는 것).
// 조합은 파생 에셋이라 레시피만 정하고 에셋은 열지 않는다. 같은 필드 값에서는 늘 같은 레시피가
// 나오므로 레벨 저장의 태그와 실행 중의 그리기가 같은 에셋을 가리킨다.
//
// 구멍을 칠한 component는 구멍 머티리얼이 있으면 모든 LOD가 그것의 조합이고, 없으면 원본
// 머티리얼을 구멍이 뚫리게 컴파일한 조합이다.
//
// 사용 예:
//   TerrainCombinations combinations(allocator);
//   const auto source = TerrainCombinationSource::Of(component, proxy);
//   if (auto built = combinations.Build(source, component.subsectionSizeQuads, names); !built) {
//       return built;
//   }
//
//   for (usize index = 0; index < combinations.Count(); ++index) {
//       if (combinations.HasRecipe(index)) { Use(combinations.Recipe(index)); }
//   }
struct TerrainCombinations {
    explicit TerrainCombinations(Allocator& allocator) noexcept
        : sources(allocator), layers(allocator) {
    }

    // 원본 머티리얼과 LOD마다 그 번호다. LOD 수는 subsection 크기가 허락하는 전부다. 품질 설정으로
    // 줄인 LOD만 그릴 때는 lodToMaterial의 앞부분을 쓴다.
    TerrainLodMaterials sources;
    // 모든 원본이 함께 쓰는 레시피 값이다(EncodeTerrainMaterialCombination의 글).
    String layers;

    // 구멍을 칠했지만 구멍 머티리얼이 없어 원본에 구멍을 뚫어야 하는지다. 참이면 원본에 따라 뚫리지
    // 않을 수 있다(14.7.1절).
    bool masksHoles = false;

    // 모두 새로 채운다. names는 배치의 layerName이 든 pool이다. 이름이 빈 배치는 뺀다. 오류:
    // subsectionSizeQuads가 TerrainSizing 값이 아니거나 배치의 텍스처 번호가 음수 InvalidArgument,
    // 이름을 읽을 수 없으면 NamePool::Acquire의 오류, 할당 실패(모두 비운 상태로 남는다).
    ROCKS_TERRAIN_API Result<void> Build(const TerrainCombinationSource& source,
                                         int32 subsectionSizeQuads, NamePool& names) noexcept;

    usize Count() const noexcept {
        return sources.materials.Size();
    }

    // index번 원본에 조합이 있는지다. 원본이 null이면 없고 엔진 기본 머티리얼을 그대로 그린다.
    bool HasRecipe(usize index) const noexcept {
        return !sources.materials[index].IsNull();
    }

    // index번 조합의 레시피다. 이 객체를 바꾸기 전까지만 쓴다. HasRecipe(index)여야 한다.
    ROCKS_TERRAIN_API DerivedAssetRecipeView Recipe(usize index) const noexcept;
};

} // namespace rocks
