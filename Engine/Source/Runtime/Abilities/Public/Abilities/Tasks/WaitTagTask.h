#pragma once

#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/Tasks/AbilityConditionTask.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>
#include <Tags/TagId.h>

namespace rocks {

// 태그가 생기거나 사라지기를 기다린다(UE UAbilityTask_WaitGameplayTagAdded, …Removed —
// Docs/Design/Abilities 7.2절). 하위 태그도 가진 것으로 본다. 이미 그러면 Start 안에서 부른다.
//
// 사용 예(기절이 풀리면 일어난다):
//   (void)WaitTagTask::Start(*this, {.tag = stunned.Id(), .until = WaitTagTask::Until::Absent},
//                            [this]() noexcept { StandUp(); });
class ROCKS_ABILITIES_API WaitTagTask final : public AbilityConditionTask {
public:
    enum class Until : uint8 {
        Present,
        Absent,
    };

    struct Options {
        tags::TagId tag{};
        Until until = Until::Present;
        // 태그를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 거짓이면 능력이 끝날 때까지 그렇게 될 때마다 부른다.
        bool once = true;
    };

    // 오류: 사전에 없는 태그면 InvalidArgument, 능력 체계가 없는 target이면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitTagTask>> Start(Ability& ability, const Options& options,
                                                Call&& function) noexcept {
        return StartNew<WaitTagTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitTagTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitTagTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    bool Holds() const noexcept override;

    Options options_;
    // 마지막으로 알린 것이다. 앞의 감시자가 태그를 도로 바꿨어도 알린 변화는 듣는다.
    bool present_ = false;
    AbilityWatchHandle watch_;
};

} // namespace rocks
