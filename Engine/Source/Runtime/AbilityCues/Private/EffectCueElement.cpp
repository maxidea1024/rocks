#include "EffectCueRuntime.h"
#include "RejectCueElement.h"

#include <AbilityCues/CueDataReader.h>
#include <AbilityCues/EffectCueElement.h>
#include <Core/Move.h>

namespace rocks {

EffectCueElement::EffectCueElement(Allocator& allocator) noexcept
    : CueElement(allocator), system(allocator), magnitudeVariable(allocator) {
}

EffectCueElement::~EffectCueElement() noexcept = default;

Result<UniquePtr<CueRuntimeElement>>
EffectCueElement::CreateRuntimeElement(CueDataReader& reader) const noexcept {
    using Made = Result<UniquePtr<CueRuntimeElement>>;
    if (system.asset.IsNull()) {
        return detail::RejectCueElement(reader, "the effect is not set");
    }

    if (!system.objectPath.IsEmpty()) {
        return detail::RejectCueElement(reader, "the effect must be an asset, not an object in it");
    }

    auto target = system.TryClone(reader.GetAllocator());
    if (!target) {
        return Made::Failure(target.Error());
    }

    auto variable = magnitudeVariable.TryClone(reader.GetAllocator());
    if (!variable) {
        return Made::Failure(variable.Error());
    }

    return reader.MakeElement<detail::EffectCueRuntime>(Move(target.Value()),
                                                        Move(variable.Value()));
}

} // namespace rocks
