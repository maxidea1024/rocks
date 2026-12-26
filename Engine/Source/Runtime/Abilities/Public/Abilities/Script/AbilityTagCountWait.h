#pragma once

#include <Abilities/Script/AbilityWait.h>
#include <Abilities/Script/AbilityWaitResults.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>

namespace rocks {

// Ability의 WaitTagCount가 주는 기다리기다(Docs/Design/Abilities 9.5절).
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API AbilityTagCountWait final : public AbilityWait {
    ROCKS_GENERATED_BODY()

public:
    explicit AbilityTagCountWait(Allocator& allocator) noexcept;
    ~AbilityTagCountWait() noexcept;

    // 마지막으로 바뀐 수다. 아직 꺼내지 않은 것이 없으면 0이다. 지금 수는 AbilitySystemComponent의
    // TagCount다.
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Count() const noexcept;

    ROCKS_FUNCTION(ScriptCallable) Array<int32> TakeCounts() noexcept;

private:
    friend struct detail::AbilityWaitAccess;

    ROCKS_NATIVE() detail::AbilityWaitResults<int32> results_;
};

} // namespace rocks
