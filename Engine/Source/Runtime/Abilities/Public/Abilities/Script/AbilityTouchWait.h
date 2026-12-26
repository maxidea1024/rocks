#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Meta/Annotations.h>
#include <ScriptWorld/TraceHit.h>

namespace rocks {

// Ability의 WaitOverlapBegin, WaitOverlapEnd, WaitHit가 주는
// 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityTouchWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTouchWait(Allocator& allocator) noexcept;
    ~AbilityTouchWait() noexcept;

    // 마지막으로 닿은 것이다. HitActor와 HitComponent는 늘 상대다. 채우는 값은 WaitTouchTask와
    // 같다.
    ROCKS_FUNCTION(ScriptCallable, Pure) Optional<TraceHit> Hit() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<TraceHit> TakeHits() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<TraceHit> results_;
};

} // namespace rocks
