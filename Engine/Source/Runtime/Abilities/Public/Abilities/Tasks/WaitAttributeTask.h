#pragma once

#include <Abilities/AbilityWatchHandle.h>
#include <Abilities/AttributeComparison.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/Tasks/AbilityConditionTask.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 수치가 어떤 값이 되기를 기다린다(UE UAbilityTask_WaitAttributeChangeThreshold —
// Docs/Design/Abilities 7.2절). 이미 그러면 Start 안에서 부른다. 넘을 때와 돌아올 때를 모두
// 들으려면 반대 조건의 task를 하나 더 시작한다.
//
// 사용 예(마나가 바닥나면 보호막을 거둔다):
//   (void)WaitAttributeTask::Start(
//       *this, {.attribute = mana, .until = AttributeComparison::LessOrEqual, .value = 0.0f},
//       [this]() noexcept { (void)End(); });
class ROCKS_ABILITIES_API WaitAttributeTask final : public AbilityConditionTask {
public:
    struct Options {
        AttributeKey attribute{};
        AttributeComparison until = AttributeComparison::Less;
        // 수치와 견줄 값이다.
        float value = 0.0f;
        // 수치를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 거짓이면 능력이 끝날 때까지 그렇게 될 때마다 부른다.
        bool once = true;
    };

    // 오류: 유한하지 않은 value면 InvalidArgument, 능력 체계가 없는 target이거나 target에 그 수치가
    // 없으면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitAttributeTask>> Start(Ability& ability, const Options& options,
                                                      Call&& function) noexcept {
        return StartNew<WaitAttributeTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitAttributeTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitAttributeTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    bool Holds() const noexcept override;
    void OnChange() noexcept;

    Options options_;
    // 수치를 가진 컴포넌트와, 그 수치가 든 묶음이다.
    ObjectHandle system_{};
    ObjectHandle set_{};
    // 마지막으로 알린 값이다. 앞의 감시자가 도로 바꿨어도 알린 변화는 듣는다.
    float current_ = 0.0f;
    AbilityWatchHandle watch_;
};

} // namespace rocks
