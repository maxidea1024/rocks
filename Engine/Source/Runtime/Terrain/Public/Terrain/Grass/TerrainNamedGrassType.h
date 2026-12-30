#pragma once

#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/SoftObjectRef.h>

namespace rocks {

class TerrainGrassType;

// 머티리얼의 grass 이름 하나와 그 이름에 놓을 grass 종류다(Docs/Design/Terrain 6.8.2절 — UE
// ULandscapeComponent::GrassTypes). TerrainComponent::grassTypes의 원소이고 grass map과 함께
// 저장된다. 게임에는 머티리얼 그래프가 없어 여기서 읽는다. 사람이 고치는 값이 아니다: 종류를
// 바꾸려면 머티리얼이나 TerrainProxy::grassTypeOverrides를 고친다.
//
// 사용 예:
//   TerrainNamedGrassType meadow(allocator);
//   meadow.name = names.TryIntern("Meadow").Value();
//   (void)meadow.grassType.TryAssign(meadowTypeId, StringView());
ROCKS_STRUCT()
struct TerrainNamedGrassType {
    ROCKS_GENERATED_BODY()

    explicit TerrainNamedGrassType(Allocator& allocator) noexcept : grassType(allocator) {
    }

    ROCKS_PROPERTY()
    Name name;

    // 비면 머티리얼이 종류를 정하지 않은 이름이다. grassTypeOverrides가 채울 수 있다.
    ROCKS_PROPERTY()
    SoftObjectRef<TerrainGrassType> grassType;
};

} // namespace rocks
