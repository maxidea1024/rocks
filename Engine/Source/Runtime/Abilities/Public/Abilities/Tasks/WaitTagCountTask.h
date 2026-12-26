#pragma once

#include <Abilities/AbilityTask.h>
#include <Abilities/AbilityWatchHandle.h>
#include <Base/Types.h>
#include <Core/Function.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

// 태그와 그 하위 태그를 가진 수가 바뀔 때마다 지금 수를 준다(UE
// UAbilityTask_WaitGameplayTagCountChanged — Docs/Design/Abilities 7.2절). 앞의 것을 알리는 동안 또
// 바뀌었으면 마지막 수만 준다. 시작할 때는 부르지 않는다. 능력이 끝나거나 EndTask를 부를 때까지
// 듣는다.
//
// 사용 예:
//   (void)WaitTagCountTask::Start(*this, {.tag = bleeding.Id()},
//                                 [this](uint32 count) noexcept { SetWounds(count); });
class ROCKS_ABILITIES_API WaitTagCountTask final : public AbilityTask {
public:
    using Callback = Function<void(uint32)>;

    struct Options {
        tags::TagId tag{};
        // 태그를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
    };

    // 오류: 사전에 없는 태그면 InvalidArgument, 능력 체계가 없는 target이면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitTagCountTask>> Start(Ability& ability, const Options& options,
                                                     Call&& function) noexcept {
        return StartNew<WaitTagCountTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitTagCountTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitTagCountTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    void Review() noexcept;

    Callback callback_;
    Options options_;
    // 태그를 가진 컴포넌트다.
    ObjectHandle system_{};
    // 마지막으로 준 수다. 아직 주지 않았으면 시작할 때의 수다.
    uint32 told_ = 0;
    AbilityWatchHandle watch_;
};

} // namespace rocks
