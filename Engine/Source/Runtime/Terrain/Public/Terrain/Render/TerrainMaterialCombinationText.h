#pragma once

#include <Core/Containers/Span.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/Render/TerrainCombinationKind.h>
#include <Terrain/Render/TerrainCombinationLayer.h>

// 지형 조합 머티리얼의 레시피 값이다(Docs/Design/Terrain 14.5.1절). 조합은 "지형 머티리얼 하나를,
// 칠한 layer가 몇 번 weightmap에 있는지에 맞춰 컴파일한 것"이고 파생 에셋(AssetSystem 24장)이다.
// 조합을 고르는 지형과 만드는 생성기가 같은 글을 써야 같은 id가 된다.
namespace rocks {

// 지형 조합 생성기의 이름이다(DerivedAssetRecipeView::generator).
inline constexpr StringView TerrainMaterialGeneratorName = "TerrainMaterial";

// 조합의 종류를 맨 앞에 적는 마커다. Heightmap은 비어 있다. layer 항목은 숫자로 시작하므로 겹치지
// 않는다.
constexpr StringView TerrainCombinationMarker(TerrainCombinationKind kind) noexcept {
    switch (kind) {
    case TerrainCombinationKind::HeightmapHoles:
        return "holes";
    case TerrainCombinationKind::Polyte:
        return "polyte";
    case TerrainCombinationKind::Heightmap:
        break;
    }

    return StringView();
}

// layers를 레시피 값으로 바꾼다: `<번호>:<소문자 layer 이름>`을 이름 byte 순으로 쉼표로 잇는다(예:
// "0:grass,1:rock"). 이름 안의 '%', ',', 제어 문자는 '%'와 16진 두 자리다. 빈 목록은 빈 글이고,
// 칠한 layer가 없는 지형의 조합이다. layers의 순서와 이름의 대소문자는 결과를 바꾸지 않는다. 이름이
// 같고 번호가 다르면 둘 다 적고(weight가 더해진다), 둘 다 같으면 하나로 줄인다. kind의 마커가
// 있으면 맨 앞에 둔다.
//
// 사용 예:
//   const TerrainCombinationLayer layers[] = {{"Rock", 1}, {"Grass", 0}};
//   String value(allocator);
//   if (auto made = EncodeTerrainMaterialCombination(allocator, layers,
//                                                    TerrainCombinationKind::Heightmap, value);
//       !made) {
//       return made;
//   }
//
//   const DerivedAssetRecipeView recipe{TerrainMaterialGeneratorName, materialId, value.View()};
//
// 오류: 빈 이름, 유효한 UTF-8이 아닌 이름 InvalidArgument, 할당 실패.
ROCKS_TERRAIN_API Result<void>
EncodeTerrainMaterialCombination(Allocator& allocator, Span<const TerrainCombinationLayer> layers,
                                 TerrainCombinationKind kind, String& out) noexcept;

} // namespace rocks
