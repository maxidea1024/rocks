#pragma once

#include <Abilities/AbilityEffectEvent.h>
#include <Abilities/AbilityEffectQuery.h>
#include <Abilities/Tasks/AbilityWatchTask.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 효과가 적용되거나 막히기를 기다린다(UE UAbilityTask_WaitGameplayEffectApplied_Self, …_Target,
// …BlockedImmunity — Docs/Design/Abilities 7.2절).
//
// 사용 예(불 피해를 받으면 되돌려준다):
//   auto query = AbilitySystem()->MakeEffectQuery();
//   if (!query || !query.Value().assetTags.Read(fire)) { return; }
//   (void)WaitEffectTask::Start(*this, {.query = &query.Value(), .once = false},
//                               [this](const AbilityEffectEvent& event) noexcept {
//                                   (void)ApplyEffectTo(event.context.instigator, reflectName);
//                               });
class ROCKS_ABILITIES_API WaitEffectTask final : public AbilityWatchTask<AbilityEffectEvent> {
public:
    enum class When : uint8 {
        // target이 효과를 받았다. 붙거나 쌓인 것과 즉시 효과다. 효과가 준 태그로 시작한 능력은 그
        // 효과도 듣는다.
        Received,
        // target이 원본인 효과가 어딘가에 적용되었다. 자신에게 건 것도 든다.
        Given,
        // target의 면역이 적용을 막았다. 알림의 effect가 막은 효과다.
        Blocked,
    };

    struct Options {
        When when = When::Received;
        // 들을 효과다. Start 안에서 베낀다. null이면 모두 듣는다. 대상이 그때 가졌던 태그는 질의에
        // 없으므로 함수가 AbilityEffectEvent::TargetTags를 본다.
        const AbilityEffectQuery* query = nullptr;
        // 붙은 효과가 주기마다 실행되는 것도 듣는다. 붙으면서 바로 한 번 실행하는 효과면 적용과
        // 실행이 따로 온다. Blocked와는 쓰지 못한다.
        bool periodic = false;
        // 듣는 Actor나 AbilitySystemComponent다. null이면 능력을 가진 쪽이다.
        ObjectHandle target{};
        // 참이면 한 번 듣고 끝난다.
        bool once = true;
    };

    // 오류: query가 아무것도 고르지 않거나 다른 태그 사전의 것이거나 Blocked에 periodic을 켰으면
    // InvalidArgument, 능력 체계가 없는 target이면 NotFound, 나머지는 AbilityTask::StartNew와 같다.
    template <class Call>
    static Result<SharedPtr<WaitEffectTask>> Start(Ability& ability, const Options& options,
                                                   Call&& function) noexcept {
        return StartNew<WaitEffectTask>(ability, Forward<Call>(function), options);
    }

    // Start만 부른다.
    WaitEffectTask(Allocator& allocator, Callback&& function, const Options& options) noexcept;

    StringView DebugName() const noexcept override {
        return "WaitEffectTask";
    }

private:
    Result<void> Prepare() noexcept override;
    Result<void> CopyQuery() noexcept;
    bool Listens(const AbilityEffectEvent& event) const noexcept;
    void OnEffect(const AbilityEffectEvent& event) noexcept;

    // query는 Prepare까지만 쓴다.
    Options options_;
    Optional<AbilityEffectQuery> query_;
};

} // namespace rocks
