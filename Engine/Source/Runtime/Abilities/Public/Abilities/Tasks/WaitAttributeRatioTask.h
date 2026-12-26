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

// 두 수치의 비가 어떤 값이 되기를 기다린다(UE UAbilityTask_WaitAttributeChangeRatioThreshold —
// Docs/Design/Abilities 7.2절). 이미 그러면 Start 안에서 부른다. 그 뒤로는 둘 가운데 하나가 바뀐
// 다음 프레임에 본다. 둘을 잇달아 바꾸는 동안의 비는 보지 않는다.
//
// 사용 예(체력이 20% 아래로 떨어지면 분노한다):
//   (void)WaitAttributeRatioTask::Start(
//       *this, {.numerator = health, .denominator = maxHealth, .ratio = 0.2f},
//       [this]() noexcept { Enrage(); });
class ROCKS_ABILITIES_API WaitAttributeRatioTask final : public AbilityConditionTask {
public:
    struct Options {
        AttributeKey numerator{};
        // 0이면 비를 셀 수 없으므로 앞의 답을 그대로 둔다. 시작할 때면 아직 아닌 것이다.
        AttributeKey denominator{};
        AttributeComparison until = AttributeComparison::Less;
        // numerator / denominator와 견줄 값이다.
        float ratio = 0.0f;
        // 두 수치를 가진 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 거짓이면 능력이 끝날 때까지 그렇게 될 때마다 부른다.
        bool once = true;
    };

    // 오류: 유한하지 않은 ratio면 InvalidArgument, 능력 체계가 없는 target이거나 target에 두
    // 수치가 모두 있지 않으면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitAttributeRatioTask>> Start(Ability& ability, const Options& options,
                                                           Call&& function) noexcept {
        return StartNew<WaitAttributeRatioTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitAttributeRatioTask(Allocator& allocator, Callback&& function,
                           const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitAttributeRatioTask";
    }

private:
    Result<void> Prepare() noexcept override;
    void OnTimer() noexcept override;
    void OnDestroy(bool ownerFinished) noexcept override;
    bool Holds() const noexcept override;
    Result<AbilityWatchHandle> Watch(const AttributeKey& attribute) noexcept;
    void OnChange() noexcept;
    // 두 수치가 든 묶음을 적어 둔다. 전에 적은 것과 같으면 참이다.
    bool FindSets(World& world) noexcept;

    Options options_;
    // 두 수치를 가진 컴포넌트다.
    ObjectHandle system_{};
    ObjectHandle numeratorSet_{};
    ObjectHandle denominatorSet_{};
    AbilityWatchHandle numeratorWatch_;
    AbilityWatchHandle denominatorWatch_;
    // 바뀐 것을 다음 프레임에 보기로 했다.
    bool pending_ = false;
};

} // namespace rocks
