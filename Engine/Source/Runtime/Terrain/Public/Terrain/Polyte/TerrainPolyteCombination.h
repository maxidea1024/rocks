#pragma once

#include <AssetRuntime/DerivedAsset.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Object/AssetId.h>
#include <Terrain/Render/TerrainCombinationSource.h>

namespace rocks {

class NamePool;

// 지형 component 하나를 Polyte 메시의 섹션으로 그리는 조합
// 머티리얼이다(Docs/Design/Terrain 16.5절). heightmap으로 그리는 TerrainCombinations와 다른 파생
// 에셋이다: 정점 입력이 Polyte뿐이고, 구멍은 메시가 잘라 두었으므로 뚫지 않는다. 메시의 단순화가
// LOD를 대신하므로 머티리얼은 LOD 0의 것 하나다.
//
// 사용 예:
//   TerrainPolyteCombination combination(allocator);
//   const auto source = TerrainCombinationSource::Of(component, proxy);
//   if (auto built = combination.Build(source, names); !built) {
//       return built;
//   }
//
//   if (combination.HasRecipe()) { Use(combination.Recipe()); }
struct TerrainPolyteCombination {
    explicit TerrainPolyteCombination(Allocator& allocator) noexcept : layers(allocator) {
    }

    // 원본 머티리얼이다. null이면 엔진 기본 머티리얼을 그대로 그린다.
    AssetId material;
    // 레시피 값이다(EncodeTerrainMaterialCombination의 글).
    String layers;

    // 모두 새로 채운다. names는 배치의 layerName이 든 pool이다. 오류: 배치의 텍스처 번호가 음수
    // InvalidArgument, 이름을 읽을 수 없으면 NamePool::Acquire의 오류, 할당 실패(모두 비운 상태로
    // 남는다).
    ROCKS_TERRAIN_API Result<void> Build(const TerrainCombinationSource& source,
                                         NamePool& names) noexcept;

    bool HasRecipe() const noexcept {
        return !material.IsNull();
    }

    // 조합의 레시피다. 이 객체를 바꾸기 전까지만 쓴다. HasRecipe()여야 한다.
    ROCKS_TERRAIN_API DerivedAssetRecipeView Recipe() const noexcept;
};

} // namespace rocks
