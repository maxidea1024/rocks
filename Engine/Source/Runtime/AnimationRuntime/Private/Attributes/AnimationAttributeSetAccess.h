#pragma once

#include "../CurveSetAccess.h"
#include <AnimationRuntime/Attributes/AnimationAttributeSet.h>

// AnimationAttributeSet의 내부 접근과 열쇠의 순서다(Docs/Design/AnimationRuntime 10.1절).
namespace rocks::animation_runtime_detail {

struct AnimationAttributeSetAccess {
    static Array<AnimationAttribute>& Values(AnimationAttributeSet& attributes) noexcept {
        return attributes.values_;
    }
};

// (본, 이름, 타입) 순이다. 이름의 순서는 커브와 같다.
inline bool AnimationAttributeKeyLess(const AnimationAttributeKey& left,
                                      const AnimationAttributeKey& right) noexcept {
    if (left.bone != right.bone) {
        return left.bone < right.bone;
    }

    if (!(left.name == right.name)) {
        return CurveNameLess(left.name, right.name);
    }

    return left.type < right.type;
}

} // namespace rocks::animation_runtime_detail
