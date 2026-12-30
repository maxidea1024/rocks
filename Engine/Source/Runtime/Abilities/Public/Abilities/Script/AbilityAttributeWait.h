#pragma once

#include <Abilities/AttributeChange.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitAttributeChange가 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityAttributeWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityAttributeWait(Allocator& allocator) noexcept;
    ~AbilityAttributeWait() noexcept;

    // 마지막 변화의 앞뒤 값이다. 아직 꺼내지 않은 것이 없으면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) float Old() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) float Now() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<AttributeChange> TakeChanges() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AttributeChange> results_;
};

} // namespace rocks
