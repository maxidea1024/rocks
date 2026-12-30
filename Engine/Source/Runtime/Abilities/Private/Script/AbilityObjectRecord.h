#pragma once

#include <Abilities/Script/AbilityScriptObject.h>
#include <Core/Move.h>
#include <Object/ObjectRefs.h>

namespace rocks {

class World;

namespace detail {

// 값을 가진 AbilityScriptObject 하나를 붙잡는다(Docs/Design/Abilities 9.2절). 능력의 시작 하나와
// AbilityWorldSystem이 나눠 쥔다. 마지막 것이 놓으면 객체가 값을 놓는다. World보다 먼저 놓는다.
struct AbilityObjectRecord {
    AbilityObjectRecord(World& owner, RootRef<AbilityScriptObject>&& made) noexcept
        : world(owner), object(Move(made)) {
    }

    ~AbilityObjectRecord();

    AbilityObjectRecord(const AbilityObjectRecord&) = delete;
    AbilityObjectRecord& operator=(const AbilityObjectRecord&) = delete;

    World& world;
    RootRef<AbilityScriptObject> object;
};

} // namespace detail
} // namespace rocks
