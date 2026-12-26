#pragma once

#include <Abilities/AttributeChange.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/Tasks/AbilityWatchTask.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 수치의 지금 값이 바뀌기를 기다린다(UE UAbilityTask_WaitAttributeChange — Docs/Design/Abilities
// 7.2절). 시작할 때는 부르지 않고, 시작하기 전에 바뀐 것도 듣지 않는다. 어떤 값이 되기를 기다리려면
// WaitAttributeTask를 쓴다.
//
// 사용 예(맞으면 투명이 풀린다):
//   (void)WaitAttributeChangeTask::Start(*this, {.attribute = health, .once = false},
//                                        [this](const AttributeChange& change) noexcept {
//                                            if (change.now < change.old) { (void)Cancel(); }
//                                        });
class ROCKS_ABILITIES_API WaitAttributeChangeTask final : public AbilityWatchTask<AttributeChange> {
public:
    struct Options {
        AttributeKey attribute{};
        // 수치를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: 능력 체계가 없는 target이거나 target에 그 수치가 없으면 NotFound, 나머지는
    // AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitAttributeChangeTask>>
    Start(Ability& ability, const Options& options, Call&& function) noexcept {
        return StartNew<WaitAttributeChangeTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitAttributeChangeTask(Allocator& allocator, Callback&& function,
                            const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitAttributeChangeTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnChange(const AttributeChange& change) noexcept;

    Options options_;
    // 수치를 가진 컴포넌트와, 그 수치가 든 묶음이다.
    ObjectHandle system_{};
    ObjectHandle set_{};
    // 마지막으로 준 값이다. 처음에는 시작할 때의 값이다.
    float told_ = 0.0f;
};

} // namespace rocks
