#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 MoveToLocation이 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityMoveWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityMoveWait(Allocator& allocator) noexcept;
    ~AbilityMoveWait() noexcept;

    // 갈 곳에 놓았는지다. 막힌 자리면 가까운 빈자리다.
    ROCKS_FUNCTION(ScriptCallable, Pure) bool HasArrived() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<bool> results_;
};

} // namespace rocks
