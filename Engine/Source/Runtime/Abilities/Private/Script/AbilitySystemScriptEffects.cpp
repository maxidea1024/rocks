// Sparks가 부르는 AbilitySystemComponent의 효과와 연출 함수다(Docs/Design/Abilities 9.4절).
#include "AbilityScriptValues.h"
#include "AbilitySystemScript.h"

#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilitySystemComponent.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>

namespace rocks {

namespace {

using EffectValues = detail::AbilityScriptValues;

constexpr detail::AbilityScriptCall EffectCall(StringView function) noexcept {
    return detail::AbilitySystemScript::Call(function);
}

AbilityCueParameters ReadCue(const AbilityScriptCue& cue) noexcept {
    AbilityCueParameters made;
    made.normalizedMagnitude = cue.normalizedMagnitude;
    made.rawMagnitude = cue.rawMagnitude;
    made.level = cue.level;
    made.instigator = cue.instigator.Handle();
    made.causer = cue.causer.Handle();
    made.sourceObject = cue.sourceObject.Handle();
    made.attachComponent = cue.attachComponent.Handle();
    made.location = cue.location;
    made.normal = cue.normal;
    made.surfaceType = cue.surfaceType;
    return made;
}

} // namespace

// --- 쓰기 ---

WeakObjectRef<AbilityEffectSpecObject>
AbilitySystemComponent::ScriptMakeEffectSpec(const SoftObjectRef<AbilityEffect>& effect,
                                             float level) noexcept {
    using Made = Result<WeakObjectRef<AbilityEffectSpecObject>>;
    auto spec = MakeEffectSpec(effect, level);
    return EffectCall("MakeEffectSpec")
        .Object(spec ? EffectValues::Make(GetWorld(), Move(spec.Value()), {})
                     : Made::Failure(spec.Error()));
}

Optional<AbilityEffectApplied>
AbilitySystemComponent::ScriptApplyEffect(const SoftObjectRef<AbilityEffect>& effect,
                                          float level) noexcept {
    return EffectCall("ApplyEffect").Value(ApplyEffect(effect, level));
}

// --- 지우기 ---

bool AbilitySystemComponent::ScriptRemoveEffect(const AbilityEffectHandle& effect) noexcept {
    return EffectCall("RemoveEffect").Check(RemoveEffect(effect));
}

bool AbilitySystemComponent::ScriptRemoveEffectStacks(const AbilityEffectHandle& effect,
                                                      int32 stacks) noexcept {
    return EffectCall("RemoveEffectStacks")
        .Check(stacks > 0 ? RemoveEffect(effect, static_cast<uint32>(stacks))
                          : Result<void>::Failure(ErrorCode::InvalidArgument));
}

int32 AbilitySystemComponent::ScriptRemoveEffects(const AbilityScriptEffectQuery& query) noexcept {
    const auto read = detail::AbilitySystemScript::EffectQuery(*this, query);
    return EffectCall("RemoveEffects")
        .Count(read ? RemoveEffects(read.Value()) : Result<uint32>::Failure(read.Error()));
}

int32 AbilitySystemComponent::ScriptRemoveEffectsWithTags(const tags::TagSet& tags) noexcept {
    const auto read = EffectValues::ToTags(GetWorld(), tags);
    return EffectCall("RemoveEffectsWithTags")
        .Count(read ? RemoveEffectsWithTags(read.Value()) : Result<uint32>::Failure(read.Error()));
}

// --- 보기 ---

Array<AbilityEffectHandle> AbilitySystemComponent::ScriptActiveEffects() const noexcept {
    Array<AbilityEffectHandle> found(*allocator_);
    (void)EffectCall("ActiveEffects").Check(ActiveEffects(found));
    return found;
}

Array<AbilityEffectHandle> AbilitySystemComponent::ScriptActiveEffectsMatching(
    const AbilityScriptEffectQuery& query) const noexcept {
    Array<AbilityEffectHandle> found(*allocator_);
    const auto read = detail::AbilitySystemScript::EffectQuery(*this, query);
    (void)EffectCall("ActiveEffectsMatching")
        .Check(read ? ActiveEffects(read.Value(), found) : Result<void>::Failure(read.Error()));
    return found;
}

SoftObjectRef<AbilityEffect>
AbilitySystemComponent::ScriptEffectAsset(const AbilityEffectHandle& effect) const noexcept {
    SoftObjectRef<AbilityEffect> made(*allocator_);
    if (const AbilityEffectTemplate* const data = EffectData(effect)) {
        made.asset = data->asset;
    }

    return made;
}

int32 AbilitySystemComponent::ScriptEffectStackCount(
    const AbilityEffectHandle& effect) const noexcept {
    return static_cast<int32>(EffectStackCount(effect));
}

Optional<float>
AbilitySystemComponent::ScriptEffectMagnitude(const AbilityEffectHandle& effect,
                                              const AttributeRef& attribute) const noexcept {
    const auto key = detail::AbilitySystemScript::Key(GetWorld(), attribute);
    if (!key) {
        EffectCall("EffectMagnitude").Warn(key.Error());
        return {};
    }

    return EffectMagnitude(effect, key.Value());
}

WeakObjectRef<Actor>
AbilitySystemComponent::ScriptEffectInstigator(const AbilityEffectHandle& effect) const noexcept {
    const AbilityEffectContext* const context = EffectContext(effect);
    return WeakObjectRef<Actor>(context != nullptr ? context->instigator : ObjectHandle{});
}

WeakObjectRef<Actor>
AbilitySystemComponent::ScriptEffectCauser(const AbilityEffectHandle& effect) const noexcept {
    const AbilityEffectContext* const context = EffectContext(effect);
    return WeakObjectRef<Actor>(context != nullptr ? context->causer : ObjectHandle{});
}

WeakObjectRef<Object>
AbilitySystemComponent::ScriptEffectSourceObject(const AbilityEffectHandle& effect) const noexcept {
    const AbilityEffectContext* const context = EffectContext(effect);
    return WeakObjectRef<Object>(context != nullptr ? context->sourceObject : ObjectHandle{});
}

// --- 고치기 ---

bool AbilitySystemComponent::ScriptSetEffectDuration(const AbilityEffectHandle& effect,
                                                     float seconds) noexcept {
    return EffectCall("SetEffectDuration").Check(SetEffectDuration(effect, seconds));
}

bool AbilitySystemComponent::ScriptAddEffectDuration(const AbilityEffectHandle& effect,
                                                     float seconds) noexcept {
    return EffectCall("AddEffectDuration").Check(AddEffectDuration(effect, seconds));
}

bool AbilitySystemComponent::ScriptSetEffectLevel(const AbilityEffectHandle& effect,
                                                  float level) noexcept {
    return EffectCall("SetEffectLevel").Check(SetEffectLevel(effect, level));
}

bool AbilitySystemComponent::ScriptSetEffectCallerValue(const AbilityEffectHandle& effect,
                                                        const tags::Tag& tag,
                                                        float value) noexcept {
    const auto id = EffectValues::ToTag(GetWorld(), tag);
    return EffectCall("SetEffectCallerValue")
        .Check(id ? SetEffectCallerValue(effect, id.Value(), value)
                  : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptSetEffectCallerValueByName(const AbilityEffectHandle& effect,
                                                              StringView name,
                                                              float value) noexcept {
    // 효과가 읽는 이름은 효과를 읽을 때 모두 들어 있다. 없는 이름은 어느 효과도 쓰지 않는다.
    const NamePool* const names = GetWorld().Objects().Names();
    const auto found =
        names != nullptr ? names->TryFind(name) : Result<Name>::Failure(ErrorCode::Unsupported);
    return EffectCall("SetEffectCallerValueByName")
        .Check(found ? SetEffectCallerValue(effect, found.Value(), value)
                     : Result<void>::Failure(found.Error()));
}

// --- 연출 ---

AbilityScriptCue AbilitySystemComponent::ScriptMakeCue() const noexcept {
    const AbilityCueParameters parameters = MakeCueParameters();
    AbilityScriptCue made;
    made.instigator = WeakObjectRef<Actor>(parameters.instigator);
    made.causer = WeakObjectRef<Actor>(parameters.causer);
    return made;
}

bool AbilitySystemComponent::ScriptExecuteCue(const tags::Tag& tag) noexcept {
    const auto id = EffectValues::ToTag(GetWorld(), tag);
    return EffectCall("ExecuteCue")
        .Check(id ? ExecuteCue(id.Value(), MakeCueParameters())
                  : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptExecuteCueWith(const tags::Tag& tag,
                                                  const AbilityScriptCue& cue) noexcept {
    const auto id = EffectValues::ToTag(GetWorld(), tag);
    return EffectCall("ExecuteCueWith")
        .Check(id ? ExecuteCue(id.Value(), ReadCue(cue)) : Result<void>::Failure(id.Error()));
}

Optional<AbilityCueHandle> AbilitySystemComponent::ScriptAddCue(const tags::Tag& tag) noexcept {
    const auto id = EffectValues::ToTag(GetWorld(), tag);
    return EffectCall("AddCue").Value(id ? AddCue(id.Value(), MakeCueParameters())
                                         : Result<AbilityCueHandle>::Failure(id.Error()));
}

Optional<AbilityCueHandle>
AbilitySystemComponent::ScriptAddCueWith(const tags::Tag& tag,
                                         const AbilityScriptCue& cue) noexcept {
    const auto id = EffectValues::ToTag(GetWorld(), tag);
    return EffectCall("AddCueWith")
        .Value(id ? AddCue(id.Value(), ReadCue(cue))
                  : Result<AbilityCueHandle>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptRemoveCue(const AbilityCueHandle& cue) noexcept {
    return EffectCall("RemoveCue").Check(RemoveCue(cue));
}

} // namespace rocks
