#pragma once

#include <Base/Guid.h>
#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/String.h>
#include <Core/Text/StringView.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>

namespace rocks {

struct TerrainPolyteGroup;

// 지형 Polyte 메시를 만드는 파생 에셋 생성기의 이름이다(DerivedAssetRecipeView::generator).
inline constexpr StringView TerrainPolyteGeneratorName = "TerrainPolyte";

// 지형 Polyte 메시의 레시피 값이다(Docs/Design/Terrain 16.3절). 묶음을 저장하는 에디터, 메시를
// 만드는 생성기, 메시를 찾는 게임이 같은 글을 써야 같은 파생 에셋이 된다.
//
// 글은 `<지형 GUID>|<칸 x>,<칸 y>|<subsection 수>,<LOD>,<위치 정밀도>,<모서리 길이 배수>,<skirt
// 깊이나 ->|<해시 64자>`다. 같은 값의 글은 하나뿐이다.
//
// 사용 예:
//   String value(allocator);
//   if (auto made = TerrainPolyteRecipe::Of(proxy.terrainGuid, group).Encode(allocator, value);
//       !made) {
//       return made;
//   }
//
//   const DerivedAssetRecipeView recipe{TerrainPolyteGeneratorName, group.level.asset,
//                                       value.View()};
struct ROCKS_TERRAIN_API TerrainPolyteRecipe {
    Guid terrainGuid;
    // 묶음의 첫 component 칸이다(TerrainPolyteGroup::firstCell).
    IntVec2 firstCell{};
    TerrainPolyteSettings settings;
    ContentHash contentHash;

    static TerrainPolyteRecipe Of(const Guid& terrainGuid,
                                  const TerrainPolyteGroup& group) noexcept;

    // 글로 바꾼다. 오류(out 그대로): null GUID나 범위 밖 설정 InvalidArgument, 할당 실패.
    Result<void> Encode(Allocator& allocator, String& out) const noexcept;

    // Encode한 글을 읽는다. 오류: Encode가 내지 않는 글(순서, 자리수, 앞의 0이나 +, 대문자 해시가
    // 다른 것 포함) InvalidArgument, 할당 실패.
    static Result<TerrainPolyteRecipe> Parse(Allocator& allocator, StringView text) noexcept;
};

} // namespace rocks
