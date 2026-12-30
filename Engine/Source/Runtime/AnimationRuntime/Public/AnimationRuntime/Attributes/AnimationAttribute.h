#pragma once

#include <Animation/AnimationAttributeBlendMode.h>
#include <AnimationRuntime/Attributes/AnimationAttributeKey.h>
#include <AnimationRuntime/Attributes/AnimationAttributeValue.h>

namespace rocks {

// pose와 함께 나르는 속성 하나다(Docs/Design/AnimationRuntime 10.1절). value의 타입은 key.type과
// 같다.
struct AnimationAttribute {
    AnimationAttributeKey key;
    // 여러 pose를 섞을 때만 쓴다.
    AnimationAttributeBlendMode mode = AnimationAttributeBlendMode::Blend;
    AnimationAttributeValue value;
};

} // namespace rocks
