#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class TerrainGrassType;

// 머티리얼의 grass 이름 하나를 다른 grass 종류로 바꾼다(Docs/Design/Terrain 6.8.1절 — UE
// ALandscapeProxy::GrassTypesOverrides의 한 항목). TerrainProxy::grassTypeOverrides의 원소다. 같은
// 이름이 여럿이면 첫 항목이다.
//
// 사용 예:
//   TerrainGrassTypeOverride snowy(allocator);
//   snowy.name = meadow;                                          // 머티리얼 노드의 이름
//   (void)snowy.grassType.TryAssign(snowyMeadowId, StringView());
ROCKS_STRUCT()
struct TerrainGrassTypeOverride {
    ROCKS_GENERATED_BODY()

    explicit TerrainGrassTypeOverride(Allocator& allocator) noexcept : grassType(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Grass", Help = "Grass name in the terrain material.")
    Name name;

    // 비우면 그 이름의 grass를 만들지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Grass",
                   Help = "Grass type to use instead. Empty creates no grass for the name.")
    SoftObjectRef<TerrainGrassType> grassType;
};

} // namespace rocks
