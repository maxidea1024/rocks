#pragma once

#include <AssetDatabase/DerivedAssetGenerator.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 칠 layer 미리보기 생성기의 이름이다(DerivedAssetRecipeView::generator).
inline constexpr StringView TerrainLayerPreviewGeneratorName = "TerrainLayerPreview";

// 칠 layer 이름을 미리보기 레시피의 값으로 바꾼다. 대소문자만 다른 이름은 같은 값이다. 오류: 빈
// 이름이나 유효한 UTF-8이 아닌 이름 InvalidArgument, 할당 실패.
//
// 사용 예:
//   String value(allocator);
//   if (auto made = EncodeTerrainLayerPreview("Grass", value); !made) { return made; }
//   auto use = recipes.Acquire({TerrainLayerPreviewGeneratorName, material, value.View()});
ROCKS_TERRAINMATERIAL_API Result<void> EncodeTerrainLayerPreview(StringView layer,
                                                                 String& out) noexcept;

// 칠 layer 하나의 썸네일이 그리는 머티리얼을 만드는 파생 에셋
// 생성기다(Docs/Design/Terrain 8.10.5절, 14.5.2절 — UE CreateLandscapeLayerThumbnailMIC). 원본은
// 지형 머티리얼(MaterialBase)이고 값은 EncodeTerrainLayerPreview의 글이다. 결과는 원본을 부모로
// 하고, 그 layer의 weight만 1이며, 정적 메시에 그리는 MaterialInstance다. 에디터만 쓴다: 패키지는
// 이 레시피를 선언하지 않는다.
//
// 등록과 Build 오류는 TerrainMaterialCombination과 같다.
class ROCKS_TERRAINMATERIAL_API TerrainLayerPreview final : public DerivedAssetGenerator {
public:
    StringView Name() const noexcept override {
        return TerrainLayerPreviewGeneratorName;
    }

    uint32 Version() const noexcept override {
        return 2;
    }

    Result<void> Describe(const DerivedAssetRecipeView& recipe,
                          DerivedAssetDescription& out) const noexcept override;
    Result<void> Build(const DerivedAssetBuildContext& context) const noexcept override;
};

} // namespace rocks
