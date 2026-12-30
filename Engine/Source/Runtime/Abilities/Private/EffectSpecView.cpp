#include "EffectSpecState.h"

#include <Abilities/EffectSpecView.h>

namespace rocks {

namespace {

Optional<float> CopyCallerValue(const float* value) noexcept {
    return value != nullptr ? Optional<float>(*value) : Optional<float>{};
}

} // namespace

const AbilityEffectTemplate& EffectSpecView::Data() const noexcept {
    return spec_.Effect();
}

const AbilityEffectContext& EffectSpecView::Context() const noexcept {
    return spec_.context;
}

float EffectSpecView::Level() const noexcept {
    return spec_.level;
}

uint32 EffectSpecView::StackCount() const noexcept {
    return spec_.stackCount;
}

const tags::TagIdSet& EffectSpecView::SourceTags() const noexcept {
    return spec_.SourceTags();
}

Optional<float> EffectSpecView::CallerValue(tags::TagId tag) const noexcept {
    return CopyCallerValue(spec_.FindCallerValue(tag, Name{}));
}

Optional<float> EffectSpecView::CallerValue(Name name) const noexcept {
    return CopyCallerValue(spec_.FindCallerValue(tags::TagId{}, name));
}

} // namespace rocks
