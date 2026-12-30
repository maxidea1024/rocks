#pragma once

#include <Core/Hash/ContentHash.h>
#include <Core/Math/IntVector.h>
#include <Core/Memory/Allocator.h>
#include <LevelAssets/LevelAsset.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>
#include <Terrain/Polyte/TerrainPolyteSettings.h>

namespace rocks {

// proxy에 저장하는 Polyte 메시 묶음 하나다(Docs/Design/Terrain 16.2절). 이 값과 지형 GUID가 파생
// 메시의 레시피를 정한다. 저장 전 처리가 채우고, 게임은 이것만으로 메시의 id를 구한다.
//
// 사용 예:
//   for (const TerrainPolyteGroup& group : proxy.polyteGroups) {
//       const auto recipe = TerrainPolyteRecipe::Of(proxy.terrainGuid, group);
//   }
ROCKS_STRUCT()
struct TerrainPolyteGroup {
    ROCKS_GENERATED_BODY()

    explicit TerrainPolyteGroup(Allocator& allocator) noexcept : level(allocator) {
    }

    // 높이를 읽는 레벨이다(파생 에셋의 원본). 이 proxy를 저장한 레벨이다: 다른 레벨에 구워 넣어도
    // 안쪽 레벨을 가리킨다.
    ROCKS_PROPERTY()
    SoftObjectRef<LevelAsset> level;

    // 묶음에서 (y, x)가 가장 작은 component의 칸(sectionBase ÷ componentSizeQuads)이다.
    ROCKS_PROPERTY()
    IntVec2 firstCell{};

    ROCKS_PROPERTY()
    TerrainPolyteSettings settings;

    // 메시의 모양을 정하는 데이터의 해시다(TerrainPolyteContentHash).
    ROCKS_PROPERTY()
    ContentHash contentHash;

    // 모든 component가 구멍뿐이라 그릴 것이 없는 묶음이다. 메시를 만들지도 찾지도 않는다.
    ROCKS_PROPERTY()
    bool isEmpty = false;
};

} // namespace rocks
