#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Hash/ContentHash.h>
#include <Core/Memory/SharedPtr.h>
#include <Terrain/Edit/TerrainCollisionMap.h>
#include <Terrain/Grass/TerrainGrassMap.h>

namespace rocks {

// 편집 소스와 함께 저장하는 grass map이다(Docs/Design/Terrain 6.8.2절 "저장"). key는 이 map을 만든
// 입력의 생성 키(TerrainGrassMapKey)다. 지금 입력의 키와 다르면 낡은 것이다: 에디터가 다시 만들
// 때까지 앞의 grass를 그대로 보이고, 쿠킹은 거부한다. placement는 만든 때의 자리의 해시
// (TerrainGrassMapPlacementKey)이고 에디터만 견준다. map이 null이면 아직 만들지 않았다.
//
// 다른 데이터에서 계산한 값이라 undo 기록에 들지 않는다. 에디터 데이터 빌드에만 있다.
struct TerrainStoredGrassMap {
    ContentHash key;
    ContentHash placement;
    SharedPtr<const TerrainGrassMap> map;
    // 같은 그림에서 나온, 충돌을 바꾸는 값이다(4.7절). map이 null이면 null이다. 머티리얼이 충돌을
    // 바꾸지 않아도 null이다.
    SharedPtr<const TerrainCollisionMap> collision;

    // 충돌 데이터가 이 값으로 만들어졌는지 견줄 해시다(TerrainCollisionData::mapHash). 바꾸는 값이
    // 없으면 0이다.
    ContentHash CollisionHash() const noexcept {
        return collision ? collision->Hash() : ContentHash{};
    }
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
