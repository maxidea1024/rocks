#include "RejectCueElement.h"
#include "SoundCueRuntime.h"

#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/SoundCueElement.h>
#include <Audio/AudioMixerTypes.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

namespace {

constexpr double SecondsPerMillisecond = 0.001;

bool IsWithin(float value, float least, float most) noexcept {
    return math::IsFinite(value) && value >= least && value <= most;
}

bool IsStrengthWithin(const CueStrength& strength, float least, float most) noexcept {
    return IsWithin(strength.minimum, least, most) && IsWithin(strength.maximum, least, most);
}

} // namespace

SoundCueElement::SoundCueElement(Allocator& allocator) noexcept
    : CueElement(allocator), sound(allocator) {
}

SoundCueElement::~SoundCueElement() noexcept = default;

Result<UniquePtr<CueRuntimeElement>>
SoundCueElement::CreateRuntimeElement(CueDataReader& reader) const noexcept {
    if (sound.asset.IsNull()) {
        return detail::RejectCueElement(reader, "the sound is not set");
    }

    if (!sound.objectPath.IsEmpty()) {
        return detail::RejectCueElement(reader, "the sound must be an asset, not an object in it");
    }

    if (!IsStrengthWithin(volume, 0.0f, audio::MaxVoiceGain)) {
        return detail::RejectCueElement(reader, "the volume must be between 0 and 4");
    }

    if (!IsStrengthWithin(pitch, audio::MinPitch, audio::MaxPitch)) {
        return detail::RejectCueElement(reader, "the pitch must be between 0.4 and 2");
    }

    if (!IsWithin(fadeOutMs, 0.0f, MaxFadeOutMs)) {
        return detail::RejectCueElement(reader, "the fade-out time must be between 0 and 60000 ms");
    }

    return reader.MakeElement<detail::SoundCueRuntime>(
        sound.asset, volume, pitch, static_cast<double>(fadeOutMs) * SecondsPerMillisecond,
        reader.GetAllocator());
}

} // namespace rocks
