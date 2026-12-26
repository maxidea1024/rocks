#include "AbilitySystemAccess.h"
#include "AbilitySystemState.h"
#include "CapturedAttribute.h"
#include "EffectSpecState.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/EffectCalculationContext.h>
#include <Platform/Fatal.h>

namespace rocks {

const AbilitySystemComponent& EffectCalculationContext::Target() const noexcept {
    return target_.Component();
}

const AbilitySystemComponent* EffectCalculationContext::Source() const noexcept {
    const SharedPtr<detail::AbilitySystemState> source = detail::AbilitySystemAccess::StateOf(
        target_.Component().GetWorld(), spec_.context.sourceComponent);
    return source ? &source->Component() : nullptr;
}

const tags::TagIdSet& EffectCalculationContext::TargetTags() const noexcept {
    return spec_.TargetTags();
}

Optional<float> EffectCalculationContext::Read(EffectCaptureIndex capture,
                                               const AttributeReadOptions& options) const noexcept {
    if (capture.value >= captured_.Size()) {
        platform::Fatal("A calculation read an attribute that it did not capture");
    }

    const detail::CapturedAttribute& captured = captured_[capture.value];
    if (captured.IsMissing()) {
        return {};
    }

    detail::AttributeQuery query{spec_.SourceTags(), spec_.TargetTags(), options.sourceFilter,
                                 options.targetFilter};
    if (options.value == AttributeCaptureValue::UpToChannel) {
        query.lastChannel = options.channel;
    }

    return captured.Read(options.value, query, options.base);
}

} // namespace rocks
