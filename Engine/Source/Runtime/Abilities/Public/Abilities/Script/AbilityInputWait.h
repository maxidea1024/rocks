#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitInputPress, WaitInputHeld, WaitInputRelease가 주는
// 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityInputWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityInputWait(Allocator& allocator) noexcept;
    ~AbilityInputWait() noexcept;

    // 기다린 게임 시간(초)이다. 아직 기다리면 0이다.
    ROCKS_FUNCTION(ScriptCallable, Pure) double Seconds() const noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<double> results_;
};

} // namespace rocks
