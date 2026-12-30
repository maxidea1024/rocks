#pragma once

#include <Abilities/AbilityStateEnd.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 StartState가 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityStateWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityStateWait(Allocator& allocator) noexcept;
    ~AbilityStateWait() noexcept;

    // 상태가 끝난 까닭이다. 능력이 끝나며 함께 끝난 것도 안다. 아직 끝나지 않았거나 Cancel로
    // 그만두었으면 Interrupted다.
    ROCKS_FUNCTION(ScriptCallable, Pure) AbilityStateEnd Reason() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<AbilityStateEnd> results_;
};

} // namespace rocks
