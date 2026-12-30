#pragma once

#include "AttributeQuery.h"
#include "CapturedAttribute.h"

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AbilityEffectTemplate.h>
#include <Abilities/AbilityTemplateSet.h>
#include <Abilities/EffectMagnitudeTemplate.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <Core/Text/StringBuilder.h>
#include <Tags/TagId.h>
#include <Tags/TagIdSet.h>

namespace rocks {

class AbilitySystemComponent;
struct AbilitySavedEffect;

} // namespace rocks

namespace rocks::detail {

class AbilitySystemState;
struct EffectContributionSource;

// 효과를 한 번 쓸 때의 값이다(UE FGameplayEffectSpec — Docs/Design/Abilities 3.5절).
// AbilityEffectSpec의 안쪽이고, 붙은 효과도 이것을 갖는다. 실행하는 동안 hook이 그 효과를 지우거나
// 다른 적용 값으로 바꿀 수 있어 함께 쥔다.
class ROCKS_ABILITIES_API EffectSpecState {
public:
    // 쓰는 쪽이 넣은 크기다.
    struct CallerValue {
        // 0이면 name으로 찾는다.
        tags::TagId tag{};
        Name name{};
        float value = 0.0f;
    };

    // 변경 하나의 셈한 크기다.
    struct ModifierValue {
        // 쌓인 수를 곱하기 전이다.
        float magnitude = 0.0f;
        // stackCount를 곱한 것이다(4.3절). 유한하다.
        float stacked = 0.0f;
        // 셈했는지다. 대상에 없는 수치의 변경은 셈하지 못해도 된다.
        bool known = false;
        // 대상에 그 수치가 있다.
        bool hasAttribute = false;
    };

    // effects의 index번째 효과다. 범위 안이어야 한다.
    EffectSpecState(SharedPtr<const AbilityTemplateSet> effects, uint32 index, float level,
                    AbilityEffectContext&& context, Allocator& allocator) noexcept;

    EffectSpecState(const EffectSpecState&) = delete;
    EffectSpecState& operator=(const EffectSpecState&) = delete;

    Result<SharedPtr<EffectSpecState>> TryClone(Allocator& allocator) const noexcept;

    // 이어지는 효과에 넘길 것이다(5.8절).
    enum class LinkedData : uint8 {
        // 레벨과 문맥만 넘긴다. 원본의 태그는 지금 다시 잡는다.
        Fresh,
        // 쓰는 쪽이 넣은 크기, 잡은 원본 Actor의 태그, 이번 적용에만 더한 효과의 태그도 넘긴다.
        Copied,
    };

    // original이 이어서 부르는 효과의 적용 값이다. index는 original의 Effects() 안의 번호다. 원본의
    // 수치는 source에서 새로 잡는다. source가 null이면 원본이 사라진 것이라 수치를 잡지 못하고,
    // 태그는 original의 것을 쓴다. 오류: 할당 실패, 문맥을 베낄 수 없으면 Unsupported.
    static Result<SharedPtr<EffectSpecState>>
    TryMakeLinked(const EffectSpecState& original, uint32 index, AbilitySystemState* source,
                  LinkedData data, Allocator& allocator) noexcept;

    // --- 저장과 복구(10장) ---

    // 저장할 값을 out에 적는다. owner는 이 적용 값이 붙은 컴포넌트다. 효과의 에셋과 시간은 붙은
    // 효과가 적는다. 오류: 할당 실패.
    Result<void> SaveTo(const AbilitySystemComponent& owner,
                        AbilitySavedEffect& out) const noexcept;

    // 저장한 효과의 적용 값이다. effects의 뿌리가 그 효과다. 굳힌 수치는 저장한 값이고, 살아 있는
    // 수치는 주인이 있으면 다시 잡는다. 저장에 없는 수치는 지금 잡는다. 사전에 없는 태그의 수를
    // skippedTags에 더한다. 크기는 셈하지 않는다. 오류: 레벨이 유한하지 않으면 InvalidArgument,
    // 할당 실패.
    static Result<SharedPtr<EffectSpecState>>
    TryRestore(const SharedPtr<const AbilityTemplateSet>& effects, const AbilitySavedEffect& saved,
               AbilitySystemState& target, uint32& skippedTags, Allocator& allocator) noexcept;

    // --- 잡기 ---

    // 원본의 태그와 수치를 잡는다. 만들 때 한 번 부른다. 오류: 할당 실패.
    Result<void> CaptureSource(AbilitySystemState& source) noexcept;

    // 대상의 태그를 잡는다. 앞에 잡은 것은 버린다. 주기 실행마다 다시 부른다. 오류: 대상의 태그
    // 사전이 효과의 것과 다르면 InvalidArgument, 할당 실패.
    Result<void> CaptureTargetTags(const AbilitySystemState& target) noexcept;

    // 대상의 태그와 수치를 잡는다. 앞에 잡은 대상의 것은 버린다. 오류는 위와 같다.
    Result<void> CaptureTarget(AbilitySystemState& target) noexcept;

    // 대상에 없어 잡지 못한 대상의 수치만 다시 잡는다. 붙은 뒤에 묶음이 생겼을 때 부른다. 오류:
    // 할당 실패.
    Result<void> RecaptureMissing(AbilitySystemState& target) noexcept;

    // 대상에 없어 잡지 못한 대상의 수치의 수다.
    usize CountMissingTargets() const noexcept;

    // --- 셈 ---

    // 변경마다 크기를 셈하고 stackCount를 곱한다. target은 수치가 있는지를 보는 데 쓴다. 대상에
    // 있는 수치의 크기를 셈하지 못하거나 곱한 것이 유한하지 않으면 InvalidArgument고, report면
    // Error를 남긴다. 오류: 위와 할당 실패. 실패하면 앞에 셈한 것이 그대로다. 한 번 성공한 뒤로는
    // 할당하지 않는다.
    Result<void> CalculateModifiers(const AbilitySystemState& target, bool report = true) noexcept;

    // CalculateModifiers가 셈하지 못하는 첫 변경과 그 까닭을 영어로 out 뒤에 더한다(진단). 예:
    // "modifier 0: the caller did not set its value". 모두 셈할 수 있으면 아무것도 더하지 않는다.
    // 직접 짠 크기를 다시 부른다.
    void DescribeModifierProblem(const AbilitySystemState& target,
                                 StringBuilderBase& out) const noexcept;

    // 기간(초)이다. Timed인 효과에만 부른다. 두 기간 수치를 곱하고 carried(앞의 적용에서 남은 초)를
    // 더한 뒤 최대 기간으로 자른다. 셈하지 못하거나 AbilityMinimumSeconds보다 짧으면 Error를 남기고
    // InvalidArgument다.
    Result<float> CalculateDuration(const AbilitySystemState& target,
                                    float carried = 0.0f) const noexcept;

    // 주기(초)다. 주기가 없으면 0이다. 짧으면 CalculateDuration과 같다.
    Result<float> CalculatePeriod() const noexcept;

    // entry의 captureModifiers로 고친 수치들을 out 끝에 더한다. Captured()와 짝이 맞는다. 오류:
    // 크기를 셈하지 못하면 Error를 남기고 InvalidArgument, 할당 실패.
    Result<void> AdjustCaptures(const AbilitySystemState& target,
                                const EffectExecutionTemplate& entry,
                                Array<CapturedAttribute>& out) const noexcept;

    // 이 효과가 수치를 읽는 조건이다. 태그 필터는 비어 있다.
    AttributeQuery Query() const noexcept {
        return AttributeQuery{sourceTags_, targetTags_};
    }

    // 붙은 효과의 크기를 정하는 살아 있는 수치다. 기간만 읽는 수치는 들지 않는다. 대상의 받는
    // 기간이 바뀌어도 이미 붙은 효과의 기간은 그대로이기 때문이다. 같은 수치를 여러 번 줄 수 있다.
    // visit(node)의 반환이 실패면 그것을 돌려준다.
    template <class Visit>
    Result<void> ForEachModifierInput(const Visit& visit) const noexcept {
        const auto visitCapture = [&](uint32 capture) noexcept {
            AttributeNode* const node =
                capture < captured_.Size() ? captured_[capture].Live() : nullptr;
            return node != nullptr ? visit(*node) : Result<void>::Success();
        };
        for (const EffectModifierTemplate& modifier : Effect().modifiers) {
            const EffectMagnitudeTemplate& magnitude = modifier.magnitude;
            if (const auto* const read = magnitude.TryGet<AttributeMagnitudeTemplate>()) {
                if (auto visited = visitCapture(read->capture); !visited) {
                    return visited;
                }
            } else if (const auto* const made = magnitude.TryGet<CalculatedMagnitudeTemplate>()) {
                for (const uint32 capture : made->captures) {
                    if (auto visited = visitCapture(capture); !visited) {
                        return visited;
                    }
                }
            }
        }

        return Result<void>::Success();
    }

    // 살아 있는 변경에 붙일 이 적용의 태그다. 오류: 할당 실패.
    Result<SharedPtr<const EffectContributionSource>>
    MakeContributionSource(Allocator& allocator) const noexcept;

    // --- 칸 ---

    const AbilityEffectTemplate& Effect() const noexcept {
        return effects_->Effect(index_);
    }

    const SharedPtr<const AbilityTemplateSet>& Effects() const noexcept {
        return effects_;
    }

    uint32 Index() const noexcept {
        return index_;
    }

    Span<const ModifierValue> Modifiers() const noexcept {
        return modifiers_.View();
    }

    Span<const CapturedAttribute> Captured() const noexcept {
        return captured_.View();
    }

    // tag가 0이면 name의 값이다. 넣지 않았으면 null이다.
    const float* FindCallerValue(tags::TagId tag, Name name) const noexcept;
    Span<const CallerValue> CallerValues() const noexcept {
        return callerValues_.View();
    }

    Result<void> SetCallerValue(tags::TagId tag, Name name, float value) noexcept;
    // values를 모두 넣는다. 아무것도 넣지 않은 적용 값에만 부른다. 오류: 할당 실패.
    Result<void> AddCallerValues(Span<const CallerValue> values) noexcept;
    // 넣은 값을 지운다. 넣지 않았으면 아무 일도 하지 않는다.
    void RemoveCallerValue(tags::TagId tag, Name name) noexcept;

    // 이번 적용에만 효과의 태그를 더한다. 태그 조건에서는 원본의 태그와 함께 본다. 오류: 할당
    // 실패. 그때는 그대로다.
    Result<void> AddAssetTag(tags::TagId tag) noexcept;

    // 이번 적용에만 원본의 태그를 더한다. 효과의 태그는 아니다. 오류: 할당 실패.
    Result<void> AddSourceTags(const tags::TagIdSet& tags) noexcept;

    // 이번 적용에만 더한 효과의 태그다.
    const tags::TagIdSet& AddedAssetTags() const noexcept {
        return addedAssetTags_;
    }

    // 만들 때 잡은 원본 Actor의 태그다.
    const tags::TagIdSet& SourceActorTags() const noexcept {
        return sourceActorTags_;
    }

    // 이 적용 값이 쓰는 메모리다.
    Allocator& MemoryAllocator() const noexcept {
        return *allocator_;
    }

    // 태그 조건이 보는 원본의 태그다. 원본 Actor, 효과 자신(EffectAssetTags), 이번 적용에만 더한
    // 효과의 태그, 효과를 만든 능력의 태그, 이 효과를 이어서 부른 적용에서 물려받은 태그를 합친
    // 것이다.
    const tags::TagIdSet& SourceTags() const noexcept {
        return sourceTags_;
    }

    // 잡은 대상의 태그다.
    const tags::TagIdSet& TargetTags() const noexcept {
        return targetTags_;
    }

    float level = 0.0f;
    uint32 stackCount = 1;
    // 쓰는 쪽이 정한 기간이다. 있으면 효과의 기간과 두 기간 수치를 보지 않는다.
    Optional<float> fixedDuration{};
    AbilityEffectContext context;
    // 이번 적용에만 대상에게 더 주는 태그다.
    tags::TagIdSet grantedTags;

private:
    // 크기를 셈하지 못한 까닭이다.
    enum class MagnitudeProblem : uint8 {
        None,
        MissingAttribute,
        MissingCallerValue,
        CalculationFailed,
        NotFinite,
    };

    // 크기 하나를 셈한 결과다.
    struct Evaluation {
        MagnitudeProblem problem = MagnitudeProblem::None;
        // CalculationFailed일 때 계산이 돌려준 오류다.
        ErrorCode error = ErrorCode::None;
        // problem이 None일 때만 뜻이 있다.
        float value = 0.0f;
    };

    // 까닭의 영어 설명을 담는 크기다.
    static constexpr usize ProblemTextBytes = 128;
    static void DescribeProblem(const Evaluation& result, StringBuilderBase& out) noexcept;

    Result<void> CopyCallerData(const EffectSpecState& original) noexcept;
    // 태그 조건이 보는 원본의 태그를 다시 모은다.
    Result<void> UpdateSourceTags() noexcept;
    Result<void> CaptureSide(AbilitySystemState& state, AttributeCaptureSide side) noexcept;
    // 기간에 곱할 두 수치를 잡는다. source가 null이면 원본의 것은 없다.
    Result<void> CaptureDurationScales(AbilitySystemState* source,
                                       AbilitySystemState& target) noexcept;
    // 저장한 문맥이다. 사라진 객체는 비운다.
    static Result<AbilityEffectContext> ReadContext(const AbilitySystemComponent& owner,
                                                    const AbilitySavedEffect& saved) noexcept;
    Result<void> RestoreCaptures(const AbilitySavedEffect& saved, AbilitySystemState* source,
                                 AbilitySystemState& target) noexcept;
    Evaluation Evaluate(const EffectMagnitudeTemplate& magnitude,
                        const AbilitySystemState& target) const noexcept;
    Evaluation EvaluateAttribute(const AttributeMagnitudeTemplate& magnitude) const noexcept;
    Evaluation EvaluateCaller(const CallerMagnitudeTemplate& magnitude) const noexcept;
    Evaluation EvaluateCalculated(const CalculatedMagnitudeTemplate& magnitude,
                                  const AbilitySystemState& target) const noexcept;
    // 기간에 곱하는 수치다. 그 수치가 없으면 1이다.
    float DurationScale(const CapturedAttribute& attribute) const noexcept;
    Result<float> CheckSeconds(const char* part, float seconds) const noexcept;
    // 변경 하나를 셈한다. 셈하지 못하면 value.known이 거짓이다.
    Evaluation CalculateModifier(usize index, const AbilitySystemState& target,
                                 ModifierValue& value) const noexcept;

    Allocator* allocator_;
    SharedPtr<const AbilityTemplateSet> effects_;
    uint32 index_ = 0;

    tags::TagIdSet sourceActorTags_;
    tags::TagIdSet addedAssetTags_;
    // 효과 자신의 태그는 아니지만 원본의 태그로 치는 것이다. 효과를 만든 능력의 태그와, 이 효과를
    // 이어서 부른 적용에만 더해 있던 태그다.
    tags::TagIdSet extraSourceTags_;
    // 위의 셋과 효과 자신의 태그를 합친 것이다. 태그 조건은 이것으로 본다.
    tags::TagIdSet sourceTags_;
    tags::TagIdSet targetTags_;
    // Effect().captures와 짝이 맞는다.
    Array<CapturedAttribute> captured_;
    CapturedAttribute outgoingDuration_;
    CapturedAttribute incomingDuration_;
    Array<CallerValue> callerValues_;
    Array<ModifierValue> modifiers_;
    // 다음 셈을 적을 자리다. 성공하면 modifiers_와 바꾼다.
    Array<ModifierValue> nextModifiers_;
};

} // namespace rocks::detail
