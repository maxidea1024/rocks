#pragma once

#include <Abilities/Save/AbilitySavedObjectKind.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <World/SoftEntityId.h>

namespace rocks {

// 저장한 능력 상태가 가리키는 객체 하나다(Docs/Design/Abilities 10.1절). 저장한 것과 다른 Actor에
// 복구할 수 있어 자기 것인지를 먼저 적는다.
ROCKS_STRUCT()
struct AbilitySavedObject {
    ROCKS_GENERATED_BODY()

    explicit AbilitySavedObject(Allocator& allocator) noexcept : object(allocator) {
    }

    ROCKS_PROPERTY() AbilitySavedObjectKind kind = AbilitySavedObjectKind::None;
    // World일 때만 쓴다.
    ROCKS_PROPERTY() SoftEntityId object;
};

} // namespace rocks
