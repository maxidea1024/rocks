#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 칸의 표가 식생 하나와 그것으로 놓은 Actor를 잇는다(Docs/Design/Foliage 9.9절 — UE
// FFoliageActor::ActorInstances). Actor는 레벨에 저장되는 보통 Actor이고 인스턴스의 값은 다른
// 식생과 같이 묶음에 있다. 리플렉션 값이라 레벨을 복제하면 사본의 Actor로 바뀐다.
ROCKS_STRUCT()
struct ROCKS_FOLIAGE_API FoliageActorRef {
    ROCKS_GENERATED_BODY()

    explicit FoliageActorRef(Allocator& allocator) noexcept : actor(allocator) {
    }

    // 칸의 타입 표의 번호와 식생 번호다. 표는 이 차례다.
    ROCKS_PROPERTY() uint32 block = 0;
    ROCKS_PROPERTY() uint32 id = 0;
    // 칸과 같은 Level에 있다. 하위 경로는 비어 있다.
    ROCKS_PROPERTY() SoftEntityId actor;
};

} // namespace rocks
