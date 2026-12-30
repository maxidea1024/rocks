#pragma once

#include <Animation/AnimationAttributeBlendMode.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>

namespace rocks {

// 이름 하나의 애니메이션 속성을 섞는 방식이다(AnimationAttributeSettings::blendModes).
ROCKS_STRUCT(DisplayName = "Animation Attribute Blend Mode")
struct AnimationAttributeBlendModeSetup {
    ROCKS_GENERATED_BODY()

    explicit AnimationAttributeBlendModeSetup(Allocator& allocator) noexcept : name(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Animation Attributes",
                   Help = "Name of the animation attribute, on any bone.")
    String name;
    ROCKS_PROPERTY(Edit, Category = "Animation Attributes",
                   Help = "How the attribute is combined when poses are blended.")
    AnimationAttributeBlendMode mode = AnimationAttributeBlendMode::Override;
};

} // namespace rocks
