#pragma once

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>

namespace rocks {

// 지형 조합 머티리얼을 만드는 파생 에셋 생성기다(Docs/Design/Terrain 14.5.1절). 원본은 지형
// 머티리얼(MaterialBase)이고 값은 EncodeTerrainMaterialCombination의 글이다. 결과는 원본을 부모로
// 하고, 칠한 layer가 몇 번 weightmap에 있는지를 정적 값으로 가지며, 지형 정점 입력만 컴파일하는
// MaterialInstance다. UE의 지형이 component마다 만드는 material instance constant에 대응한다.
//
// 사용 예:
//   TerrainMaterialCombination combination;      // table보다 오래 산다
//   if (auto added = table.AddDerivedGenerator(combination); !added) { return added; }
//
// Build 오류: 원본이 MaterialBase가 아니면 TypeMismatch, 빈 weightmap 엔진 텍스처를 열지 못하면
// NotFound(layer가 있을 때), 참조 모으기 오류, 할당 실패.
class ROCKS_TERRAINMATERIAL_API TerrainMaterialCombination final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return TerrainMaterialGeneratorName;
    }

    uint32 Version() const noexcept override {
        return 1;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override;
    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override;
};

} // namespace rocks
