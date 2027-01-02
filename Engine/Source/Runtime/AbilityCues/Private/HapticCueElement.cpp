#include "HapticCueRuntime.h"
#include "RejectCueElement.h"
#include "WorldHapticCueRuntime.h"

#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/HapticCueElement.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>

namespace rocks {

HapticCueElement::HapticCueElement(Allocator& allocator) noexcept
    : CueElement(allocator), effect(allocator), playbackTag(allocator), attenuation(allocator) {
}

HapticCueElement::~HapticCueElement() noexcept = default;

Result<UniquePtr<CueRuntimeElement>>
HapticCueElement::CreateRuntimeElement(CueDataReader& reader) const noexcept {
    if (effect.asset.IsNull()) {
        return detail::RejectCueElement(reader, "the haptic effect is not set");
    }

    if (!effect.objectPath.IsEmpty()) {
        return detail::RejectCueElement(reader,
                                        "the haptic effect must be an asset, not an object in it");
    }

    if (looping && !reader.IsLoop()) {
        return detail::RejectCueElement(reader, "a looping haptic effect must be in the loop list");
    }

    // 월드에서 내지 않으면 쓰지 않는 값이다.
    if (playInWorld) {
        if (!math::IsFinite(worldIntensity) || worldIntensity < 0.0f) {
            return detail::RejectCueElement(reader, "the haptic intensity must be 0 or greater");
        }

        if (!attenuation.objectPath.IsEmpty()) {
            return detail::RejectCueElement(
                reader, "the haptic attenuation must be an asset, not an object in it");
        }

        return reader.MakeElement<detail::WorldHapticCueRuntime>(
            effect.asset, attenuation.asset, worldIntensity, looping, reader.GetAllocator());
    }

    auto tag = playbackTag.TryClone(reader.GetAllocator());
    if (!tag) {
        return Result<UniquePtr<CueRuntimeElement>>::Failure(tag.Error());
    }

    return reader.MakeElement<detail::HapticCueRuntime>(effect.asset, looping, Move(tag.Value()),
                                                        reader.GetAllocator());
}

} // namespace rocks
