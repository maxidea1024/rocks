#pragma once

#include <Core/Hash/ContentHash.h>
#include <Object/AssetId.h>

namespace rocks {

// 쿠커가 기억하는 지형 머티리얼 하나의 grass와 물리 머티리얼 정보다(Docs/Design/Terrain 6.8.2절
// "쿠킹"·4.7.5절). 같은 머티리얼을 쓰는 component마다 함수까지 다시 열어 읽지 않게 한다.
struct TerrainCookedGrassMaterial {
    AssetId material;
    // 읽은 때의 머티리얼, 부모, 함수의 지문이다. 달라졌으면 다시 읽는다.
    ContentHash closure;
    // 생성 키에 드는 머티리얼 해시다(TerrainGrassMaterial::hash).
    ContentHash hash;
    // grass를 내는 머티리얼인지다.
    bool hasGrass = false;
    // 충돌의 물리 머티리얼을 정하는 머티리얼인지다.
    bool hasPhysicalMaterials = false;
};

} // namespace rocks
