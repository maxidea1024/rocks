#include "AbilityCueLibrary.h"
#include "QueuedAbilityCue.h"

#include <AbilityCues/CuePlayContext.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

AbilityCueEvent CuePlayContext::Event() const noexcept {
    return cue_.event;
}

tags::TagId CuePlayContext::Tag() const noexcept {
    return cue_.tag;
}

AssetId CuePlayContext::Cue() const noexcept {
    return library_.Cue(entry_)->asset;
}

ObjectHandle CuePlayContext::Component() const noexcept {
    return cue_.component;
}

ObjectHandle CuePlayContext::Target() const noexcept {
    return cue_.target;
}

const AbilityCueParameters& CuePlayContext::Parameters() const noexcept {
    return cue_.parameters;
}

float CuePlayContext::Magnitude() const noexcept {
    const float magnitude = cue_.parameters.normalizedMagnitude;
    // NaN은 어떤 비교도 거짓이라 0이 된다.
    return magnitude > 0.0f ? math::Min(magnitude, 1.0f) : 0.0f;
}

AssetManager& CuePlayContext::Assets() const noexcept {
    return library_.Manager();
}

Result<AssetLease> CuePlayContext::LoadedAsset(AssetId asset) const noexcept {
    return library_.LoadedAsset(entry_, asset);
}

Result<void> CuePlayContext::Refuse(const char* problem) noexcept {
    refusal_ = problem;
    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks
