#pragma once

#include <Object/AssetId.h>
#include <Base/Guid.h>
#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>

namespace rocks {

// 실행 중에 만든 LevelInstanceActor가 서버에 올려 둔 레벨이다(Docs/Design/GameNetworking 6.50절).
// 실행 중에 생긴 Actor의 Entity ID는 서버와 클라이언트가 달라 인스턴스 Guid를 스스로 유도할 수
// 없다. 그래서 서버가 쓴 값을 그대로 보낸다. 올라와 있지 않으면 instance가 빈 값이다.
ROCKS_STRUCT()
struct LevelInstanceSource {
    ROCKS_GENERATED_BODY()

    // 그 Level의 인스턴스 Guid다(World::GetLevelInstanceGuid).
    ROCKS_PROPERTY() Guid instance;
    ROCKS_PROPERTY() AssetId level;
    // 그 Level의 레벨 Transform이다(World::GetLevelTransform). 두 쪽의 내용이 같은 자리에 놓여야
    // 하므로 줄이지 않는다.
    ROCKS_PROPERTY(NetQuantize = "Full") Transform transform;
};

} // namespace rocks
