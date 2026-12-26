// Sparks로 쓰는 효과 조건과 계산이 부르는 함수다(Docs/Design/Abilities 9.7절).
#include "../AttributeAggregate.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptValues.h"
#include "AbilitySystemScript.h"
#include "EffectScriptScope.h"

#include <Abilities/AbilityEffectContext.h>
#include <Abilities/AttributeReadOptions.h>
#include <Abilities/EffectCalculationContext.h>
#include <Abilities/EffectExecutionContext.h>
#include <Abilities/EffectExecutionOutput.h>
#include <Abilities/EffectRuleContext.h>
#include <Abilities/Script/EffectCalculationScript.h>
#include <Abilities/Script/EffectConditionScript.h>
#include <Abilities/Script/EffectExecutionScript.h>
#include <Abilities/Script/EffectMagnitudeScript.h>
#include <Abilities/Script/EffectScript.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks {

// --- EffectScript ---

EffectScript::EffectScript(Allocator& allocator) noexcept : allocator_(&allocator) {
}

EffectScript::~EffectScript() noexcept = default;

void EffectScript::Warn(StringView function, ErrorCode error) const noexcept {
    detail::WarnAbilityScript("EffectScript", function, error);
}

const detail::EffectScriptScope* EffectScript::Scope(StringView function) const noexcept {
    if (scope_ == nullptr) {
        Warn(function, ErrorCode::NotReady);
    }

    return scope_;
}

float EffectScript::Level() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Level");
    return scope != nullptr ? scope->effect.Level() : 0.0f;
}

int32 EffectScript::StackCount() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("StackCount");
    return scope != nullptr ? static_cast<int32>(scope->effect.StackCount()) : 0;
}

Optional<float> EffectScript::CallerValue(const tags::Tag& tag) const noexcept {
    constexpr StringView Function("CallerValue");
    const detail::EffectScriptScope* const scope = Scope(Function);
    if (scope == nullptr) {
        return {};
    }

    const auto id = detail::AbilityScriptValues::ToTag(scope->world, tag);
    if (!id) {
        Warn(Function, id.Error());
        return {};
    }

    return scope->effect.CallerValue(id.Value());
}

Optional<float> EffectScript::CallerValueByName(StringView name) const noexcept {
    const detail::EffectScriptScope* const scope = Scope("CallerValueByName");
    if (scope == nullptr) {
        return {};
    }

    // 아직 없는 이름이면 넣은 값도 없다.
    const NamePool* const names = scope->world.Objects().Names();
    const auto found =
        names != nullptr ? names->TryFind(name) : Result<Name>::Failure(ErrorCode::NotFound);
    return found ? scope->effect.CallerValue(found.Value()) : Optional<float>();
}

WeakObjectRef<AbilitySystemComponent> EffectScript::Target() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Target");
    return scope != nullptr ? WeakObjectRef<AbilitySystemComponent>(scope->target.Handle())
                            : WeakObjectRef<AbilitySystemComponent>();
}

WeakObjectRef<AbilitySystemComponent> EffectScript::Source() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Source");
    return scope != nullptr
               ? WeakObjectRef<AbilitySystemComponent>(scope->effect.Context().sourceComponent)
               : WeakObjectRef<AbilitySystemComponent>();
}

WeakObjectRef<Actor> EffectScript::Instigator() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Instigator");
    return scope != nullptr ? WeakObjectRef<Actor>(scope->effect.Context().instigator)
                            : WeakObjectRef<Actor>();
}

WeakObjectRef<Actor> EffectScript::Causer() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Causer");
    return scope != nullptr ? WeakObjectRef<Actor>(scope->effect.Context().causer)
                            : WeakObjectRef<Actor>();
}

WeakObjectRef<Object> EffectScript::SourceObject() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("SourceObject");
    return scope != nullptr ? detail::AbilityScriptValues::ToObject(
                                  scope->world, scope->effect.Context().sourceObject)
                            : WeakObjectRef<Object>();
}

Optional<TraceHit> EffectScript::Hit() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Hit");
    return scope != nullptr && scope->effect.Context().hit.HasValue()
               ? Optional<TraceHit>(
                     detail::AbilityScriptValues::FromHit(scope->effect.Context().hit.Value()))
               : Optional<TraceHit>();
}

Optional<Vec3d> EffectScript::Origin() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Origin");
    return scope != nullptr ? scope->effect.Context().origin : Optional<Vec3d>();
}

tags::TagSet EffectScript::CopyTags(StringView function, bool ofSource) const noexcept {
    tags::TagSet made(*allocator_);
    if (const detail::EffectScriptScope* const scope = Scope(function)) {
        const auto copied =
            tags::TryFromTagIdSet(ofSource ? scope->effect.SourceTags() : scope->targetTags, made);
        if (!copied) {
            Warn(function, copied.Error());
        }
    }

    return made;
}

tags::TagSet EffectScript::SourceTags() const noexcept {
    return CopyTags("SourceTags", true);
}

tags::TagSet EffectScript::TargetTags() const noexcept {
    return CopyTags("TargetTags", false);
}

bool EffectScript::HasTag(StringView function, bool ofSource, const tags::Tag& tag) const noexcept {
    const detail::EffectScriptScope* const scope = Scope(function);
    if (scope == nullptr) {
        return false;
    }

    const auto id = detail::AbilityScriptValues::ToTag(scope->world, tag);
    if (!id) {
        Warn(function, id.Error());
        return false;
    }

    return (ofSource ? scope->effect.SourceTags() : scope->targetTags).Has(id.Value());
}

bool EffectScript::SourceHasTag(const tags::Tag& tag) const noexcept {
    return HasTag("SourceHasTag", true, tag);
}

bool EffectScript::TargetHasTag(const tags::Tag& tag) const noexcept {
    return HasTag("TargetHasTag", false, tag);
}

// --- EffectConditionScript ---

EffectConditionScript::EffectConditionScript(Allocator& allocator) noexcept
    : EffectScript(allocator) {
}

EffectConditionScript::~EffectConditionScript() noexcept = default;

Result<bool> EffectConditionScript::ReceiveCanApply() noexcept {
    return Result<bool>::Failure(ErrorCode::Unsupported);
}

float EffectConditionScript::RandomFloat() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("RandomFloat");
    return scope != nullptr && scope->condition != nullptr ? scope->condition->RandomFloat() : 0.0f;
}

// --- EffectCalculationScript ---

EffectCalculationScript::EffectCalculationScript(Allocator& allocator) noexcept
    : EffectScript(allocator) {
}

EffectCalculationScript::~EffectCalculationScript() noexcept = default;

Optional<float>
EffectCalculationScript::ReadWith(StringView function, StringView name,
                                  const AttributeReadOptions& options) const noexcept {
    const detail::EffectScriptScope* const scope = Scope(function);
    if (scope == nullptr || scope->calculation == nullptr) {
        return {};
    }

    const detail::EffectScriptSetup::Capture* const capture = scope->setup.FindCapture(name);
    if (capture == nullptr) {
        Warn(function, ErrorCode::NotFound);
        return {};
    }

    return scope->calculation->Read(capture->index, options);
}

Optional<float> EffectCalculationScript::Read(StringView name) const noexcept {
    return ReadWith("Read", name, {});
}

Optional<float> EffectCalculationScript::ReadAs(StringView name,
                                                AttributeCaptureValue value) const noexcept {
    constexpr StringView Function("ReadAs");
    if (value == AttributeCaptureValue::UpToChannel) {
        Warn(Function, ErrorCode::InvalidArgument);
        return {};
    }

    return ReadWith(Function, name, {.value = value});
}

Optional<float> EffectCalculationScript::ReadUpTo(StringView name, int32 channel) const noexcept {
    constexpr StringView Function("ReadUpTo");
    if (channel < 0 || channel >= detail::AttributeAggregate::ChannelCount) {
        Warn(Function, ErrorCode::InvalidArgument);
        return {};
    }

    return ReadWith(
        Function, name,
        {.value = AttributeCaptureValue::UpToChannel, .channel = static_cast<uint8>(channel)});
}

Optional<float> EffectCalculationScript::ReadTagged(StringView name, AttributeCaptureValue value,
                                                    const tags::Tag& sourceTag,
                                                    const tags::Tag& targetTag) const noexcept {
    constexpr StringView Function("ReadTagged");
    const detail::EffectScriptScope* const scope = Scope(Function);
    if (scope == nullptr) {
        return {};
    }

    if (value == AttributeCaptureValue::UpToChannel) {
        Warn(Function, ErrorCode::InvalidArgument);
        return {};
    }

    const tags::TagDictionary* const dictionary = scope->world.Tags();
    if (dictionary == nullptr) {
        Warn(Function, ErrorCode::Unsupported);
        return {};
    }

    tags::TagIdSet sources(*dictionary, *allocator_);
    tags::TagIdSet targets(*dictionary, *allocator_);
    const auto add = [&](const tags::Tag& tag, tags::TagIdSet& set) noexcept {
        if (tag == tags::Tag{}) {
            return true;
        }

        const auto id = detail::AbilityScriptValues::ToTag(scope->world, tag);
        const auto added = id ? set.TryAdd(id.Value()) : Result<bool>::Failure(id.Error());
        if (!added) {
            Warn(Function, added.Error());
        }

        return added.IsOk();
    };
    if (!add(sourceTag, sources) || !add(targetTag, targets)) {
        return {};
    }

    return ReadWith(Function, name,
                    {.value = value, .sourceFilter = &sources, .targetFilter = &targets});
}

AttributeRef EffectCalculationScript::CapturedAttribute(StringView name) const noexcept {
    constexpr StringView Function("CapturedAttribute");
    const detail::EffectScriptScope* const scope = Scope(Function);
    if (scope == nullptr) {
        return {};
    }

    const detail::EffectScriptSetup::Capture* const capture = scope->setup.FindCapture(name);
    NamePool* const names = scope->world.Objects().Names();
    const auto made = capture == nullptr ? Result<Name>::Failure(ErrorCode::NotFound)
                      : names == nullptr ? Result<Name>::Failure(ErrorCode::Unsupported)
                                         : names->TryIntern(capture->attribute.View());
    if (!made) {
        Warn(Function, made.Error());
        return {};
    }

    AttributeRef found;
    found.set = capture->set;
    found.attribute = made.Value();
    return found;
}

// --- EffectMagnitudeScript ---

EffectMagnitudeScript::EffectMagnitudeScript(Allocator& allocator) noexcept
    : EffectCalculationScript(allocator) {
}

EffectMagnitudeScript::~EffectMagnitudeScript() noexcept = default;

Result<float> EffectMagnitudeScript::ReceiveCalculate() const noexcept {
    return Result<float>::Failure(ErrorCode::Unsupported);
}

// --- EffectExecutionScript ---

EffectExecutionScript::EffectExecutionScript(Allocator& allocator) noexcept
    : EffectCalculationScript(allocator) {
}

EffectExecutionScript::~EffectExecutionScript() noexcept = default;

Result<void> EffectExecutionScript::ReceiveExecute() noexcept {
    return Result<void>::Failure(ErrorCode::Unsupported);
}

EffectExecutionOutput* EffectExecutionScript::Output(StringView function) const noexcept {
    const detail::EffectScriptScope* const scope = Scope(function);
    return scope != nullptr ? scope->output : nullptr;
}

void EffectExecutionScript::AddChange(const AttributeRef& attribute, AttributeOp op,
                                      float magnitude) noexcept {
    constexpr StringView Function("AddChange");
    EffectExecutionOutput* const output = Output(Function);
    if (output == nullptr) {
        return;
    }

    const auto key = detail::AbilitySystemScript::Key(Scope(Function)->world, attribute);
    if (!key) {
        Warn(Function, key.Error());
    }

    // 빈 수치는 계산 전체를 실패하게 한다.
    output->Add(key ? key.Value() : AttributeKey{}, op, magnitude);
}

void EffectExecutionScript::AddCaptured(StringView name, AttributeOp op, float magnitude) noexcept {
    constexpr StringView Function("AddCaptured");
    EffectExecutionOutput* const output = Output(Function);
    if (output == nullptr) {
        return;
    }

    const detail::EffectScriptSetup::Capture* const capture =
        Scope(Function)->setup.FindCapture(name);
    if (capture == nullptr) {
        Warn(Function, ErrorCode::NotFound);
    }

    output->Add(capture != nullptr ? capture->key : AttributeKey{}, op, magnitude);
}

void EffectExecutionScript::HandleStacks() noexcept {
    if (EffectExecutionOutput* const output = Output("HandleStacks")) {
        output->HandleStacks();
    }
}

void EffectExecutionScript::HandleCues() noexcept {
    if (EffectExecutionOutput* const output = Output("HandleCues")) {
        output->HandleCues();
    }
}

void EffectExecutionScript::ApplyLinks() noexcept {
    if (EffectExecutionOutput* const output = Output("ApplyLinks")) {
        output->ApplyLinks();
    }
}

AbilityEffectHandle EffectExecutionScript::Effect() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("Effect");
    return scope != nullptr && scope->execution != nullptr ? scope->execution->Effect()
                                                           : AbilityEffectHandle{};
}

float EffectExecutionScript::RandomFloat() const noexcept {
    const detail::EffectScriptScope* const scope = Scope("RandomFloat");
    return scope != nullptr && scope->execution != nullptr ? scope->execution->RandomFloat() : 0.0f;
}

} // namespace rocks
