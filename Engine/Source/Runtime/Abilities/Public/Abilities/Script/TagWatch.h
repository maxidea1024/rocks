#pragma once

#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Meta/Annotations.h>
#include <Object/Event.h>
#include <Object/Object.h>
#include <Tags/TagId.h>

namespace rocks {

namespace detail {
class AbilityScriptWatches;
class AbilitySystemState;
} // namespace detail

// 태그 하나의 수를 듣는 Sparks 객체다(UE UAbilityAsync_WaitGameplayTagCountChanged —
// Docs/Design/Abilities 9.4절). AbilitySystemComponent의 WatchTag가 준다. 컴포넌트가 World를 떠날
// 때까지 살고, 같은 태그면 같은 객체다. C++는 AbilitySystemComponent::WatchTag에 함수를 건다.
//
// 사용 예(Sparks):
//   on Stunned.CountChanged(old: int32, now: int32) { Icon.SetVisible(now > 0); }
ROCKS_CLASS(ScriptType)
class ROCKS_ABILITIES_API TagWatch final : public Object {
    ROCKS_GENERATED_BODY()

public:
    explicit TagWatch(Allocator& allocator) noexcept;
    ~TagWatch() noexcept;

    // 태그나 그 하위 태그를 받은 수가 바뀌었다.
    ROCKS_PROPERTY(ScriptAssignable, Params = "old,now") Event<int32, int32> countChanged;

    // 지금 받은 수다.
    ROCKS_FUNCTION(ScriptCallable, Pure) int32 Count() const noexcept;
    ROCKS_FUNCTION(ScriptCallable, Pure) bool IsPresent() const noexcept {
        return Count() > 0;
    }

private:
    friend class detail::AbilityScriptWatches;

    ROCKS_NATIVE() WeakPtr<detail::AbilitySystemState> state_;
    ROCKS_NATIVE() tags::TagId tag_;
};

} // namespace rocks
