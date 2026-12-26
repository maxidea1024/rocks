#include "EffectSpecState.h"

#include "AbilitySystemState.h"
#include "AttributeSolver.h"
#include "AttributeTable.h"
#include "EffectContributionSource.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityEffectIssue.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectDurationSet.generated.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Platform/PlatformMath.h>

namespace rocks::detail {

namespace {

// state의 수치 key를 out에 잡는다. 없으면 out은 잡지 못한 값이 된다.
Result<void> CaptureAttribute(AbilitySystemState& state, const AttributeKey& key, bool snapshot,
                              CapturedAttribute& out, Allocator& allocator) noexcept {
    return out.Take(state.Attributes().Share(key), snapshot, allocator);
}

const AttributeKey& OutgoingDurationKey() noexcept {
    static const AttributeKey key = AttributeKey::Of<EffectDurationSet>("outgoing");
    return key;
}

const AttributeKey& IncomingDurationKey() noexcept {
    static const AttributeKey key = AttributeKey::Of<EffectDurationSet>("incoming");
    return key;
}

} // namespace

EffectSpecState::EffectSpecState(SharedPtr<const AbilityTemplateSet> effects, uint32 index,
                                 float newLevel, AbilityEffectContext&& newContext,
                                 Allocator& allocator) noexcept
    : level(newLevel), context(Move(newContext)), grantedTags(effects->Dictionary(), allocator),
      allocator_(&allocator), effects_(Move(effects)), index_(index),
      sourceActorTags_(effects_->Dictionary(), allocator),
      addedAssetTags_(effects_->Dictionary(), allocator),
      extraSourceTags_(effects_->Dictionary(), allocator),
      sourceTags_(effects_->Dictionary(), allocator),
      targetTags_(effects_->Dictionary(), allocator), captured_(allocator),
      callerValues_(allocator), modifiers_(allocator), nextModifiers_(allocator) {
}

Result<SharedPtr<EffectSpecState>> EffectSpecState::TryClone(Allocator& allocator) const noexcept {
    using Cloned = Result<SharedPtr<EffectSpecState>>;
    auto newContext = context.TryClone(allocator);
    if (!newContext) {
        return Cloned::Failure(newContext.Error());
    }

    auto made = SharedPtr<EffectSpecState>::TryMake(allocator, effects_, index_, level,
                                                    Move(newContext.Value()), allocator);
    if (!made) {
        return made;
    }

    EffectSpecState& copy = *made.Value();
    copy.stackCount = stackCount;
    copy.fixedDuration = fixedDuration;
    if (auto copied = copy.grantedTags.TryCopyFrom(grantedTags); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.sourceActorTags_.TryCopyFrom(sourceActorTags_); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.addedAssetTags_.TryCopyFrom(addedAssetTags_); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.extraSourceTags_.TryCopyFrom(extraSourceTags_); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.sourceTags_.TryCopyFrom(sourceTags_); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.targetTags_.TryCopyFrom(targetTags_); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto reserved = copy.captured_.TryReserve(captured_.Size()); !reserved) {
        return Cloned::Failure(reserved.Error());
    }

    for (const CapturedAttribute& attribute : captured_) {
        auto cloned = attribute.TryClone(allocator);
        if (!cloned) {
            return Cloned::Failure(cloned.Error());
        }

        (void)copy.captured_.TryPushBack(Move(cloned.Value()));
    }

    auto outgoing = outgoingDuration_.TryClone(allocator);
    auto incoming = incomingDuration_.TryClone(allocator);
    if (!outgoing || !incoming) {
        return Cloned::Failure(!outgoing ? outgoing.Error() : incoming.Error());
    }

    copy.outgoingDuration_ = Move(outgoing.Value());
    copy.incomingDuration_ = Move(incoming.Value());
    if (auto copied = copy.callerValues_.TryAppend(callerValues_.View()); !copied) {
        return Cloned::Failure(copied.Error());
    }

    if (auto copied = copy.modifiers_.TryAppend(modifiers_.View()); !copied) {
        return Cloned::Failure(copied.Error());
    }

    return made;
}

Result<SharedPtr<EffectSpecState>> EffectSpecState::TryMakeLinked(const EffectSpecState& original,
                                                                  uint32 index,
                                                                  AbilitySystemState* source,
                                                                  LinkedData data,
                                                                  Allocator& allocator) noexcept {
    using Linked = Result<SharedPtr<EffectSpecState>>;
    auto newContext = original.context.TryClone(allocator);
    if (!newContext) {
        return Linked::Failure(newContext.Error());
    }

    auto made = SharedPtr<EffectSpecState>::TryMake(
        allocator, original.effects_, index, original.level, Move(newContext.Value()), allocator);
    if (!made) {
        return made;
    }

    EffectSpecState& linked = *made.Value();
    if (source != nullptr) {
        if (auto captured = linked.CaptureSource(*source); !captured) {
            return Linked::Failure(captured.Error());
        }
    }

    if (data == LinkedData::Copied) {
        if (auto copied = linked.CopyCallerData(original); !copied) {
            return Linked::Failure(copied.Error());
        }
    }

    // 원본의 태그는 처음 쏜 때의 것이다.
    if (data == LinkedData::Copied || source == nullptr) {
        if (auto copied = linked.sourceActorTags_.TryCopyFrom(original.sourceActorTags_); !copied) {
            return Linked::Failure(copied.Error());
        }
    }

    if (auto updated = linked.UpdateSourceTags(); !updated) {
        return Linked::Failure(updated.Error());
    }

    return made;
}

Result<void> EffectSpecState::AddSourceTags(const tags::TagIdSet& tags) noexcept {
    for (const tags::TagId tag : tags.Tags()) {
        if (auto added = extraSourceTags_.TryAdd(tag); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return UpdateSourceTags();
}

Result<void> EffectSpecState::CopyCallerData(const EffectSpecState& original) noexcept {
    if (auto copied = callerValues_.TryAppend(original.callerValues_.View()); !copied) {
        return copied;
    }

    // 능력의 태그처럼 쓰는 쪽이 더한 것은 이어지는 효과에서도 원본의 태그로 친다.
    if (auto copied = extraSourceTags_.TryCopyFrom(original.extraSourceTags_); !copied) {
        return copied;
    }

    for (const tags::TagId tag : original.addedAssetTags_.Tags()) {
        if (auto added = extraSourceTags_.TryAdd(tag); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    return Result<void>::Success();
}

// --- 잡기 ---

Result<void> EffectSpecState::UpdateSourceTags() noexcept {
    if (auto copied = sourceTags_.TryCopyFrom(sourceActorTags_); !copied) {
        return copied;
    }

    const tags::TagIdSet* const own[] = {&Effect().assetTags, &addedAssetTags_, &extraSourceTags_};
    for (const tags::TagIdSet* const set : own) {
        for (const tags::TagId tag : set->Tags()) {
            if (auto added = sourceTags_.TryAdd(tag); !added) {
                return Result<void>::Failure(added.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> EffectSpecState::CaptureSide(AbilitySystemState& state,
                                          AttributeCaptureSide side) noexcept {
    const Array<AttributeCapture>& captures = Effect().captures;
    if (auto resized = captured_.TryResize(captures.Size()); !resized) {
        return resized;
    }

    for (usize index = 0; index < captures.Size(); ++index) {
        const AttributeCapture& capture = captures[index];
        if (capture.side != side) {
            continue;
        }

        if (auto captured = CaptureAttribute(state, capture.attribute, capture.snapshot,
                                             captured_[index], *allocator_);
            !captured) {
            return captured;
        }
    }

    return Result<void>::Success();
}

Result<void> EffectSpecState::CaptureDurationScales(AbilitySystemState* source,
                                                    AbilitySystemState& target) noexcept {
    if (source != nullptr) {
        // 쏜 때의 원본이 기간을 정한다. 날아가는 동안 버프가 끝나도 그대로다. UE도 굳힌다.
        if (auto captured = CaptureAttribute(*source, OutgoingDurationKey(), true,
                                             outgoingDuration_, *allocator_);
            !captured) {
            return captured;
        }
    }

    return CaptureAttribute(target, IncomingDurationKey(), false, incomingDuration_, *allocator_);
}

Result<void> EffectSpecState::CaptureSource(AbilitySystemState& source) noexcept {
    if (const TagCountMap* const tags = source.Tags(); tags != nullptr) {
        if (auto copied = sourceActorTags_.TryCopyFrom(tags->Owned()); !copied) {
            return copied;
        }
    }

    if (auto updated = UpdateSourceTags(); !updated) {
        return updated;
    }

    // 쏜 때의 원본이 기간을 정한다. 날아가는 동안 버프가 끝나도 그대로다. UE도 굳힌다.
    if (auto captured =
            CaptureAttribute(source, OutgoingDurationKey(), true, outgoingDuration_, *allocator_);
        !captured) {
        return captured;
    }

    return CaptureSide(source, AttributeCaptureSide::Source);
}

Result<void> EffectSpecState::CaptureTargetTags(const AbilitySystemState& target) noexcept {
    const TagCountMap* const tags = target.Tags();
    if (tags == nullptr) {
        targetTags_.Clear();
        return Result<void>::Success();
    }

    // 태그의 번호는 사전마다 다르다.
    if (&tags->Dictionary() != &targetTags_.Dictionary()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return targetTags_.TryCopyFrom(tags->Owned());
}

Result<void> EffectSpecState::CaptureTarget(AbilitySystemState& target) noexcept {
    if (auto captured = CaptureTargetTags(target); !captured) {
        return captured;
    }

    if (auto captured =
            CaptureAttribute(target, IncomingDurationKey(), false, incomingDuration_, *allocator_);
        !captured) {
        return captured;
    }

    return CaptureSide(target, AttributeCaptureSide::Target);
}

Result<void> EffectSpecState::RecaptureMissing(AbilitySystemState& target) noexcept {
    const Array<AttributeCapture>& captures = Effect().captures;
    for (usize index = 0; index < captured_.Size(); ++index) {
        const AttributeCapture& capture = captures[index];
        if (capture.side != AttributeCaptureSide::Target || !captured_[index].IsMissing()) {
            continue;
        }

        if (auto captured = CaptureAttribute(target, capture.attribute, capture.snapshot,
                                             captured_[index], *allocator_);
            !captured) {
            return captured;
        }
    }

    return Result<void>::Success();
}

usize EffectSpecState::CountMissingTargets() const noexcept {
    const Array<AttributeCapture>& captures = Effect().captures;
    usize count = 0;
    for (usize index = 0; index < captured_.Size(); ++index) {
        count +=
            captures[index].side == AttributeCaptureSide::Target && captured_[index].IsMissing();
    }

    return count;
}

Result<SharedPtr<const EffectContributionSource>>
EffectSpecState::MakeContributionSource(Allocator& allocator) const noexcept {
    using Made = Result<SharedPtr<const EffectContributionSource>>;
    tags::TagIdSet source(effects_->Dictionary(), allocator);
    if (auto copied = source.TryCopyFrom(sourceTags_); !copied) {
        return Made::Failure(copied.Error());
    }

    tags::TagIdSet target(effects_->Dictionary(), allocator);
    if (auto copied = target.TryCopyFrom(targetTags_); !copied) {
        return Made::Failure(copied.Error());
    }

    auto made = SharedPtr<EffectContributionSource>::TryMake(allocator, effects_, Move(source),
                                                             Move(target));
    if (!made) {
        return Made::Failure(made.Error());
    }

    return Made::Success(SharedPtr<const EffectContributionSource>(Move(made.Value())));
}

// --- 셈 ---

void EffectSpecState::DescribeProblem(const Evaluation& result, StringBuilderBase& out) noexcept {
    // 자리가 넉넉해 실패하지 않는다.
    switch (result.problem) {
    case MagnitudeProblem::None:
        (void)out.TryAppend("no problem");
        break;
    case MagnitudeProblem::MissingAttribute:
        (void)out.TryAppend("the attribute it reads does not exist");
        break;
    case MagnitudeProblem::MissingCallerValue:
        (void)out.TryAppend("the caller did not set its value");
        break;
    case MagnitudeProblem::CalculationFailed:
        (void)out.TryAppendFormat("its calculation failed with {}", ErrorCodeName(result.error));
        break;
    case MagnitudeProblem::NotFinite:
        (void)out.TryAppend("the result is not finite");
        break;
    }
}

EffectSpecState::Evaluation
EffectSpecState::EvaluateAttribute(const AttributeMagnitudeTemplate& magnitude) const noexcept {
    if (magnitude.capture >= captured_.Size() || captured_[magnitude.capture].IsMissing()) {
        return {.problem = MagnitudeProblem::MissingAttribute};
    }

    AttributeQuery query{sourceTags_, targetTags_, &magnitude.sourceTags, &magnitude.targetTags};
    if (magnitude.value == AttributeCaptureValue::UpToChannel) {
        query.lastChannel = magnitude.channel;
    }

    float value = captured_[magnitude.capture].Read(magnitude.value, query);
    if (magnitude.curve) {
        value = magnitude.curve->Evaluate(value);
    }

    return {.value = magnitude.coefficient.At(level) * (value + magnitude.preAdd.At(level)) +
                     magnitude.postAdd.At(level)};
}

EffectSpecState::Evaluation
EffectSpecState::EvaluateCaller(const CallerMagnitudeTemplate& magnitude) const noexcept {
    if (const float* const given = FindCallerValue(magnitude.tag, magnitude.name)) {
        return {.value = *given};
    }

    return {.problem =
                magnitude.optional ? MagnitudeProblem::None : MagnitudeProblem::MissingCallerValue,
            .value = magnitude.fallback};
}

EffectSpecState::Evaluation
EffectSpecState::EvaluateCalculated(const CalculatedMagnitudeTemplate& magnitude,
                                    const AbilitySystemState& target) const noexcept {
    const EffectCalculationContext context(target, *this, captured_.View());
    const auto calculated = [&]() noexcept {
        const AttributeSolver::Calculation calculating;
        return magnitude.calculation->Calculate(context);
    }();
    if (!calculated) {
        return {.problem = MagnitudeProblem::CalculationFailed, .error = calculated.Error()};
    }

    const float value =
        magnitude.coefficient.At(level) * (calculated.Value() + magnitude.preAdd.At(level)) +
        magnitude.postAdd.At(level);
    return {.value = magnitude.finalCurve ? magnitude.finalCurve->Evaluate(value) : value};
}

EffectSpecState::Evaluation
EffectSpecState::Evaluate(const EffectMagnitudeTemplate& magnitude,
                          const AbilitySystemState& target) const noexcept {
    Evaluation result;
    if (const auto* const leveled = magnitude.TryGet<LeveledMagnitudeTemplate>()) {
        result.value = leveled->magnitude.At(level);
    } else if (const auto* const attribute = magnitude.TryGet<AttributeMagnitudeTemplate>()) {
        result = EvaluateAttribute(*attribute);
    } else if (const auto* const caller = magnitude.TryGet<CallerMagnitudeTemplate>()) {
        result = EvaluateCaller(*caller);
    } else {
        result = EvaluateCalculated(magnitude.Get<CalculatedMagnitudeTemplate>(), target);
    }

    if (result.problem == MagnitudeProblem::None && !math::IsFinite(result.value)) {
        result.problem = MagnitudeProblem::NotFinite;
    }

    return result;
}

EffectSpecState::Evaluation
EffectSpecState::CalculateModifier(usize index, const AbilitySystemState& target,
                                   ModifierValue& value) const noexcept {
    const EffectModifierTemplate& modifier = Effect().modifiers[index];
    Evaluation result = Evaluate(modifier.magnitude, target);
    float stacked = result.value;
    if (result.problem == MagnitudeProblem::None && Effect().scaleByStacks) {
        stacked =
            StackAttributeMagnitude(modifier.op, result.value, static_cast<float>(stackCount));
        result.problem =
            math::IsFinite(stacked) ? MagnitudeProblem::None : MagnitudeProblem::NotFinite;
    }

    value.known = result.problem == MagnitudeProblem::None;
    value.magnitude = value.known ? result.value : 0.0f;
    value.stacked = value.known ? stacked : 0.0f;
    return result;
}

Result<void> EffectSpecState::AdjustCaptures(const AbilitySystemState& target,
                                             const EffectExecutionTemplate& entry,
                                             Array<CapturedAttribute>& out) const noexcept {
    if (auto reserved = out.TryReserve(captured_.Size()); !reserved) {
        return reserved;
    }

    for (const CapturedAttribute& attribute : captured_) {
        auto cloned = attribute.TryClone(*allocator_);
        if (!cloned) {
            return Result<void>::Failure(cloned.Error());
        }

        (void)out.TryPushBack(Move(cloned.Value()));
    }

    const Array<AttributeCapture>& captures = Effect().captures;
    for (usize item = 0; item < entry.captureModifiers.Size(); ++item) {
        const EffectCaptureModifierTemplate& change = entry.captureModifiers[item];
        const EffectModifierTemplate& modifier = change.modifier;
        if (!modifier.sourceTags.Matches(sourceTags_) ||
            !modifier.targetTags.Matches(targetTags_)) {
            continue;
        }

        // 고치기 전의 수치로 셈한다.
        const Evaluation result = Evaluate(modifier.magnitude, target);
        if (result.problem != MagnitudeProblem::None) {
            StringBuilder<ProblemTextBytes> problem(*allocator_);
            DescribeProblem(result, problem);
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) has no magnitude for capture modifier {Item}: "
                       "{Problem}",
                       Effect().name, item, problem.View());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize index = 0; index < out.Size(); ++index) {
            if (!(captures[index].attribute == modifier.attribute) ||
                captures[index].side != change.side) {
                continue;
            }

            if (auto adjusted = out[index].Adjust(
                    {.op = modifier.op, .channel = modifier.channel, .magnitude = result.value},
                    *allocator_);
                !adjusted) {
                return adjusted;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> EffectSpecState::CalculateModifiers(const AbilitySystemState& target,
                                                 bool report) noexcept {
    const Array<EffectModifierTemplate>& modifiers = Effect().modifiers;
    // 둘 다 자리를 잡아 두면 다음부터 할당하지 않는다.
    if (auto resized = nextModifiers_.TryResize(modifiers.Size()); !resized) {
        return resized;
    }

    if (auto reserved = modifiers_.TryReserve(modifiers.Size()); !reserved) {
        return reserved;
    }

    bool failed = false;
    for (usize index = 0; index < modifiers.Size(); ++index) {
        ModifierValue& value = nextModifiers_[index];
        value.hasAttribute = target.Attributes().Find(modifiers[index].attribute) != nullptr;
        const Evaluation result = CalculateModifier(index, target, value);
        if (value.known || !value.hasAttribute) {
            continue;
        }

        failed = true;
        if (report) {
            StringBuilder<ProblemTextBytes> problem(*allocator_);
            DescribeProblem(result, problem);
            Log::Error(LogAbilities,
                       "Ability Effect ({Asset}) has no magnitude for modifier {Item}: {Problem}",
                       Effect().name, index, problem.View());
        }
    }

    if (failed) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Array<ModifierValue> previous = Move(modifiers_);
    modifiers_ = Move(nextModifiers_);
    nextModifiers_ = Move(previous);
    return Result<void>::Success();
}

void EffectSpecState::DescribeModifierProblem(const AbilitySystemState& target,
                                              StringBuilderBase& out) const noexcept {
    const Array<EffectModifierTemplate>& modifiers = Effect().modifiers;
    for (usize index = 0; index < modifiers.Size(); ++index) {
        if (target.Attributes().Find(modifiers[index].attribute) == nullptr) {
            continue;
        }

        ModifierValue value;
        value.hasAttribute = true;
        const Evaluation result = CalculateModifier(index, target, value);
        if (!value.known) {
            StringBuilder<ProblemTextBytes> problem(*allocator_);
            DescribeProblem(result, problem);
            out.AppendFormat("modifier {}: {}", index, problem.View());
            return;
        }
    }
}

float EffectSpecState::DurationScale(const CapturedAttribute& attribute) const noexcept {
    return attribute.IsMissing() ? 1.0f : attribute.Read(AttributeCaptureValue::Current, Query());
}

Result<float> EffectSpecState::CheckSeconds(const char* part, float seconds) const noexcept {
    // NaN도 여기서 걸린다.
    if (seconds >= AbilityMinimumSeconds && math::IsFinite(seconds)) {
        return Result<float>::Success(seconds);
    }

    Log::Error(LogAbilities,
               "Ability Effect ({Asset}) has a {Part} of {Seconds} s. It must be at least one "
               "millisecond",
               Effect().name, part, seconds);
    return Result<float>::Failure(ErrorCode::InvalidArgument);
}

Result<float> EffectSpecState::CalculateDuration(const AbilitySystemState& target,
                                                 float carried) const noexcept {
    if (fixedDuration.HasValue()) {
        return CheckSeconds("duration", fixedDuration.Value() + carried);
    }

    const AbilityEffectTemplate& effect = Effect();
    Evaluation result = Evaluate(effect.duration.Value(), target);
    float seconds = result.value;
    float limit = seconds;
    if (result.problem == MagnitudeProblem::None && effect.maxDuration.HasValue()) {
        result = Evaluate(effect.maxDuration.Value(), target);
        limit = result.value;
    }

    if (result.problem != MagnitudeProblem::None) {
        StringBuilder<ProblemTextBytes> problem(*allocator_);
        DescribeProblem(result, problem);
        Log::Error(LogAbilities, "Ability Effect ({Asset}) has no duration: {Problem}", effect.name,
                   problem.View());
        return Result<float>::Failure(ErrorCode::InvalidArgument);
    }

    seconds *= DurationScale(outgoingDuration_) * DurationScale(incomingDuration_);
    seconds += carried;
    if (effect.maxDuration.HasValue() && seconds > limit) {
        seconds = limit;
    }

    return CheckSeconds("duration", seconds);
}

Result<float> EffectSpecState::CalculatePeriod() const noexcept {
    return Effect().HasPeriod() ? CheckSeconds("period", Effect().period.At(level))
                                : Result<float>::Success(0.0f);
}

// --- 칸 ---

const float* EffectSpecState::FindCallerValue(tags::TagId tag, Name name) const noexcept {
    for (const CallerValue& value : callerValues_) {
        if (tag.IsValid() ? value.tag == tag : !value.tag.IsValid() && value.name == name) {
            return &value.value;
        }
    }

    return nullptr;
}

Result<void> EffectSpecState::SetCallerValue(tags::TagId tag, Name name, float value) noexcept {
    for (CallerValue& known : callerValues_) {
        if (known.tag == tag && known.name == name) {
            known.value = value;
            return Result<void>::Success();
        }
    }

    return callerValues_.TryPushBack(CallerValue{tag, name, value});
}

Result<void> EffectSpecState::AddCallerValues(Span<const CallerValue> values) noexcept {
    return callerValues_.TryAppend(values);
}

void EffectSpecState::RemoveCallerValue(tags::TagId tag, Name name) noexcept {
    for (usize index = 0; index < callerValues_.Size(); ++index) {
        if (callerValues_[index].tag == tag && callerValues_[index].name == name) {
            (void)callerValues_.TryRemoveAt(index);
            return;
        }
    }
}

Result<void> EffectSpecState::AddAssetTag(tags::TagId tag) noexcept {
    auto merged = sourceTags_.TryAdd(tag);
    if (!merged) {
        return Result<void>::Failure(merged.Error());
    }

    if (auto added = addedAssetTags_.TryAdd(tag); !added) {
        if (merged.Value()) {
            (void)sourceTags_.Remove(tag);
        }

        return Result<void>::Failure(added.Error());
    }

    return Result<void>::Success();
}

} // namespace rocks::detail
