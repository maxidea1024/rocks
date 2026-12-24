#include "CameraShakeCueRuntime.h"
#include "RejectCueElement.h"

#include <AbilityCues/CameraShakeCueElement.h>
#include <AbilityCues/CueDataReader.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

// 멈출 때까지 끝나지 않는 흔들림인지다.
bool IsEndlessShake(const CameraShakeDefinition& shake) noexcept {
    for (const CameraShakePatternSettings& pattern : shake.patterns) {
        if (pattern.duration <= 0.0) {
            return true;
        }
    }

    return false;
}

bool IsDistance(double value) noexcept {
    return math::IsFinite(value) && value >= 0.0;
}

bool IsScale(float value) noexcept {
    return math::IsFinite(value) && value >= 0.0f;
}

} // namespace

CameraShakeCueElement::CameraShakeCueElement(Allocator& allocator) noexcept
    : CueElement(allocator), shake(allocator) {
}

CameraShakeCueElement::~CameraShakeCueElement() noexcept = default;

Result<UniquePtr<CueRuntimeElement>>
CameraShakeCueElement::CreateRuntimeElement(CueDataReader& reader) const noexcept {
    if (shake.patterns.IsEmpty()) {
        return detail::RejectCueElement(reader, "the camera shake has no pattern");
    }

    if (!CanStartCameraShake(shake)) {
        return detail::RejectCueElement(reader, "the camera shake has a value that is not finite");
    }

    if (!reader.IsLoop() && IsEndlessShake(shake)) {
        return detail::RejectCueElement(reader, "an endless camera shake must be in the loop list");
    }

    if (!IsScale(strength.minimum) || !IsScale(strength.maximum)) {
        return detail::RejectCueElement(reader, "the shake strength must not be negative");
    }

    if (playSpace == CameraShakePlaySpace::UserDefined) {
        return detail::RejectCueElement(reader, "the play space must be the camera or the world");
    }

    if (everyPlayer && (!IsDistance(innerRadius) || !IsDistance(outerRadius))) {
        return detail::RejectCueElement(reader, "the shake radii must not be negative");
    }

    if (everyPlayer && !(math::IsFinite(falloff) && falloff > 0.0)) {
        return detail::RejectCueElement(reader, "the shake falloff must be positive");
    }

    CameraShakeDefinition copy(reader.GetAllocator());
    copy.singleInstance = shake.singleInstance;
    if (auto copied = copy.patterns.TryAppend(shake.patterns.View()); !copied) {
        return Result<UniquePtr<CueRuntimeElement>>::Failure(copied.Error());
    }

    Optional<detail::ShakeReach> reach;
    if (everyPlayer) {
        reach.Emplace(
            detail::ShakeReach{.inner = innerRadius, .outer = outerRadius, .falloff = falloff});
    }

    return reader.MakeElement<detail::CameraShakeCueRuntime>(Move(copy), strength, playSpace,
                                                             reach);
}

} // namespace rocks
