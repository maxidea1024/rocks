#pragma once

#include <Abilities/AttributeCaptureSide.h>
#include <Abilities/EffectModifierTemplate.h>
#include <Core/Memory/Allocator.h>
#include <Tags/TagDictionary.h>

namespace rocks {

// EffectCaptureModifier의 실행 값이다(Docs/Design/Abilities 5.6절).
struct EffectCaptureModifierTemplate {
    EffectCaptureModifierTemplate(const tags::TagDictionary& dictionary,
                                  Allocator& allocator) noexcept
        : modifier(dictionary, allocator) {
    }

    EffectModifierTemplate modifier;
    AttributeCaptureSide side = AttributeCaptureSide::Target;
};

} // namespace rocks
