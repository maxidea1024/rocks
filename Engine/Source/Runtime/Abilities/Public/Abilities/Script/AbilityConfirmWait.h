#pragma once

#include <Abilities/ConfirmAnswer.h>
#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitConfirm, WaitCancel이 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityConfirmWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityConfirmWait(Allocator& allocator) noexcept;
    ~AbilityConfirmWait() noexcept;

    // 플레이어의 답이다. 아직 없으면 Cancelled다.
    ROCKS_FUNCTION(ScriptCallable, Pure) ConfirmAnswer Answer() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<ConfirmAnswer> results_;
};

} // namespace rocks
