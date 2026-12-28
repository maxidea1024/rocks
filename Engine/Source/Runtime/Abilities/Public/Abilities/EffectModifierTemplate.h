#pragma once

#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeOp.h>
#include <Abilities/EffectMagnitudeTemplate.h>
#include <Base/Types.h>
#include <Core/Memory/Allocator.h>
#include <Tags/ResolvedTagRequirements.h>

namespace rocks {

// EffectModifier의 실행 값이다(Docs/Design/Abilities 3.4절).
struct EffectModifierTemplate {
    EffectModifierTemplate(const tags::TagDictionary& dictionary, Allocator& allocator) noexcept
        : sourceTags(dictionary, allocator), targetTags(dictionary, allocator) {
    }

    AttributeKey attribute{};
    AttributeOp op = AttributeOp::Add;
    uint8 channel = 0;
    EffectMagnitudeTemplate magnitude{};
    tags::ResolvedTagRequirements sourceTags;
    tags::ResolvedTagRequirements targetTags;
};

} // namespace rocks
