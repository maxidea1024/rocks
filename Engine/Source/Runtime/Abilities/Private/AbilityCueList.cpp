#include "AbilityCueList.h"

#include "AbilitySystemState.h"
#include "AbilityWorldState.h"

#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilityCueNotice.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/IAbilityCueSink.h>
#include <Core/Assert.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 효과의 신호 cue에 딸려 보낼 값이다. 크기는 부른 쪽이 더한다.
AbilityCueParameters ParametersOf(const EffectSpecState& spec,
                                  const EffectCueTemplate& cue) noexcept {
    const AbilityEffectContext& context = spec.context;
    AbilityCueParameters parameters;
    parameters.normalizedMagnitude = cue.NormalizedLevel(spec.level);
    parameters.level = spec.level;
    parameters.instigator = context.instigator;
    parameters.causer = context.causer;
    parameters.sourceObject = context.sourceObject;
    if (context.hit.HasValue()) {
        const HitResult& hit = context.hit.Value();
        parameters.location = hit.impactPoint;
        parameters.normal = hit.impactNormal;
        parameters.physicalMaterial = hit.physicalMaterial;
    } else if (context.origin.HasValue()) {
        parameters.location = context.origin.Value();
    }

    return parameters;
}

// 붙어 있는 동안의 신호가 보내는 크기다. 태그 조건은 붙어 있는 동안 바뀌므로 보지 않는다. 주기
// 효과의 변경은 실행할 때만 하므로 0이다. UE와 같다(8.2절).
float AttachedMagnitude(const EffectSpecState& spec, const EffectCueTemplate& cue) noexcept {
    float sum = 0.0f;
    if (!cue.magnitude.IsValid() || spec.Effect().HasPeriod()) {
        return sum;
    }

    const Array<EffectModifierTemplate>& modifiers = spec.Effect().modifiers;
    for (usize index = 0; index < modifiers.Size(); ++index) {
        const EffectSpecState::ModifierValue& value = spec.Modifiers()[index];
        if (modifiers[index].attribute == cue.magnitude && value.known) {
            sum += value.stacked;
        }
    }

    return sum;
}

// 실행 한 번이 실제로 한 크기다.
float AppliedMagnitude(const EffectSpecState& spec, const EffectCueTemplate& cue,
                       Span<const float> applied) noexcept {
    float sum = 0.0f;
    if (!cue.magnitude.IsValid()) {
        return sum;
    }

    const Array<EffectModifierTemplate>& modifiers = spec.Effect().modifiers;
    for (usize index = 0; index < modifiers.Size(); ++index) {
        if (modifiers[index].attribute == cue.magnitude) {
            sum += applied[index];
        }
    }

    return sum;
}

} // namespace

AbilityCueList::AbilityCueList(AbilitySystemState& owner, const SharedPtr<AbilityWorldState>& world,
                               Allocator& allocator) noexcept
    : owner_(owner), world_(world), counts_(allocator), shown_(allocator), added_(allocator) {
}

// --- 세기 ---

Result<void> AbilityCueList::TryAdd(tags::TagId tag) noexcept {
    TagCountMap* const tags = owner_.Tags();
    if (tags == nullptr) {
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto count = counts_.FindOrAdd(tag.value);
    if (!count) {
        return Result<void>::Failure(count.Error());
    }

    if (auto reserved = shown_.TryReserve(counts_.Count()); !reserved) {
        return reserved;
    }

    // 태그의 수가 넘치지 않으면 이 수도 넘치지 않는다.
    if (auto granted = tags->TryAdd(tag, TagGrant::Effect); !granted) {
        return granted;
    }

    ++*count.Value().value;
    return Result<void>::Success();
}

void AbilityCueList::Remove(tags::TagId tag) noexcept {
    uint32* const count = counts_.Find(tag.value);
    ROCKS_ASSERT(count != nullptr && *count > 0);
    --*count;
    (void)owner_.Tags()->Remove(tag, TagGrant::Effect);
}

// --- 보내기 ---

void AbilityCueList::Send(AbilityCueEvent event, tags::TagId tag,
                          const AbilityCueParameters& parameters,
                          const EffectSpecState* spec) noexcept {
    const TagCountMap* const tags = owner_.Tags();
    if (!world_ || tags == nullptr) {
        return;
    }

    if (world_->cueSink == nullptr) {
        if (!world_->reportedNoCueSink) {
            world_->reportedNoCueSink = true;
            Log::Debug(LogAbilities,
                       "Ability cues are not played in this world. The first is {Tag}",
                       tags->Dictionary().Name(tag));
        }

        return;
    }

    const AbilitySystemComponent& component = owner_.Component();
    const AbilityCueNotice notice{.event = event,
                                  .tag = tag,
                                  .component = component.Handle(),
                                  .target = component.AvatarActor(),
                                  .parameters = parameters,
                                  .context = spec != nullptr ? &spec->context : nullptr,
                                  .sourceTags = spec != nullptr ? &spec->SourceTags() : nullptr,
                                  .targetTags = spec != nullptr ? &spec->TargetTags() : nullptr};
    world_->cueSink->HandleCue(component.GetWorld(), notice);
}

void AbilityCueList::SendStart(tags::TagId tag, const AbilityCueParameters& parameters,
                               const EffectSpecState* spec) noexcept {
    if (!shown_.Contains(tag)) {
        // TryAdd가 자리를 잡아 두었다.
        (void)shown_.TryPushBack(tag);
    }

    Send(AbilityCueEvent::Started, tag, parameters, spec);
    Send(AbilityCueEvent::Active, tag, parameters, spec);
}

void AbilityCueList::SendEnd(tags::TagId tag, const AbilityCueParameters& parameters,
                             const EffectSpecState* spec) noexcept {
    const uint32* const count = counts_.Find(tag.value);
    if (count != nullptr && *count > 0) {
        return;
    }

    for (usize index = 0; index < shown_.Size(); ++index) {
        if (shown_[index] == tag) {
            (void)shown_.TryRemoveAt(index);
            Send(AbilityCueEvent::Removed, tag, parameters, spec);
            return;
        }
    }
}

void AbilityCueList::Start(const EffectSpecState& spec, bool again) noexcept {
    for (const EffectCueTemplate& cue : spec.Effect().cues) {
        AbilityCueParameters parameters = ParametersOf(spec, cue);
        parameters.rawMagnitude = AttachedMagnitude(spec, cue);
        for (const tags::TagId tag : cue.tags.Tags()) {
            if (again || !shown_.Contains(tag)) {
                SendStart(tag, parameters, &spec);
            }
        }
    }
}

void AbilityCueList::Finish(const EffectSpecState& spec) noexcept {
    for (const EffectCueTemplate& cue : spec.Effect().cues) {
        AbilityCueParameters parameters = ParametersOf(spec, cue);
        parameters.rawMagnitude = AttachedMagnitude(spec, cue);
        for (const tags::TagId tag : cue.tags.Tags()) {
            SendEnd(tag, parameters, &spec);
        }
    }
}

void AbilityCueList::Execute(const EffectSpecState& spec, Span<const float> applied) noexcept {
    for (const EffectCueTemplate& cue : spec.Effect().cues) {
        AbilityCueParameters parameters = ParametersOf(spec, cue);
        parameters.rawMagnitude = AppliedMagnitude(spec, cue, applied);
        for (const tags::TagId tag : cue.tags.Tags()) {
            Send(AbilityCueEvent::Executed, tag, parameters, &spec);
        }
    }
}

bool AbilityCueList::WantsMagnitude(const AbilityEffectTemplate& effect) noexcept {
    for (const EffectCueTemplate& cue : effect.cues) {
        if (cue.magnitude.IsValid()) {
            return true;
        }
    }

    return false;
}

// --- 코드가 보내는 신호 ---

void AbilityCueList::Execute(tags::TagId tag, const AbilityCueParameters& parameters) noexcept {
    Send(AbilityCueEvent::Executed, tag, parameters, nullptr);
}

Result<uint64> AbilityCueList::Add(tags::TagId tag,
                                   const AbilityCueParameters& parameters) noexcept {
    if (auto reserved = added_.TryReserve(added_.Size() + 1); !reserved) {
        return Result<uint64>::Failure(reserved.Error());
    }

    if (auto added = TryAdd(tag); !added) {
        return Result<uint64>::Failure(added.Error());
    }

    const uint64 serial = nextSerial_++;
    (void)added_.TryPushBack(Added{serial, tag, parameters});
    SendStart(tag, parameters, nullptr);
    return Result<uint64>::Success(serial);
}

Result<void> AbilityCueList::Remove(uint64 serial) noexcept {
    for (usize index = 0; index < added_.Size(); ++index) {
        if (added_[index].serial == serial) {
            const Added removed = added_[index];
            (void)added_.TryRemoveAt(index);
            Remove(removed.tag);
            SendEnd(removed.tag, removed.parameters, nullptr);
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::NotFound);
}

// --- 수명 ---

uint32 AbilityCueList::RemapHandles(ActorRegenerationRemap remap, void* user) noexcept {
    uint32 changed = 0;
    for (Added& added : added_) {
        AbilityCueParameters& parameters = added.parameters;
        changed += RemapRegenerationHandle(parameters.instigator, remap, user) +
                   RemapRegenerationHandle(parameters.causer, remap, user) +
                   RemapRegenerationHandle(parameters.sourceObject, remap, user) +
                   RemapRegenerationHandle(parameters.attachComponent, remap, user);
    }

    return changed;
}

void AbilityCueList::Close() noexcept {
    added_.Clear();
    counts_.Clear();
    while (!shown_.IsEmpty()) {
        const tags::TagId tag = shown_.Last();
        (void)shown_.TryPopBack();
        Send(AbilityCueEvent::Removed, tag, {}, nullptr);
    }
}

} // namespace rocks::detail
