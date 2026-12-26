#include "HapticCueRuntime.h"
#include "RejectCueElement.h"

#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/HapticCueElement.h>
#include <Core/Move.h>

namespace rocks {

HapticCueElement::HapticCueElement(Allocator& allocator) noexcept
    : CueElement(allocator), effect(allocator), playbackTag(allocator) {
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

    auto tag = playbackTag.TryClone(reader.GetAllocator());
    if (!tag) {
        return Result<UniquePtr<CueRuntimeElement>>::Failure(tag.Error());
    }

    return reader.MakeElement<detail::HapticCueRuntime>(effect.asset, looping, Move(tag.Value()),
                                                        reader.GetAllocator());
}

} // namespace rocks
