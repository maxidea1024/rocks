#pragma once

#include <Animation/AnimationAttributeType.h>
#include <Core/Text/Name.h>

namespace rocks {

// 속성 하나를 가리는 열쇠다(Docs/Design/AnimationRuntime 10.1절). 본과 이름이 같아도 타입이 다르면
// 다른 속성이다.
struct AnimationAttributeKey {
    // 메시의 본 번호다.
    uint16 bone = 0;
    Name name;
    AnimationAttributeType type = AnimationAttributeType::Float;

    friend bool operator==(const AnimationAttributeKey& left,
                           const AnimationAttributeKey& right) noexcept {
        return left.bone == right.bone && left.type == right.type && left.name == right.name;
    }
};

} // namespace rocks
