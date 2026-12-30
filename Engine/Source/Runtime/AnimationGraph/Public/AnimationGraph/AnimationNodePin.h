#pragma once

#include <AnimationGraph/AnimationPinType.h>
#include <AnimationGraph/AnimationValueSlot.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 노드의 핀 하나다(Docs/Design/AnimationGraph 13.3절). pose 입력은 꼭 이어야 한다. 값 입력은 잇지
// 않으면 핀에 적은 값을, 적지 않았으면 defaultValue를 쓴다.
struct AnimationNodePin {
    // 문서가 간선과 값을 적을 때 쓰는 이름이다. 노드 안에서 대소문자를 구별하지 않고 하나뿐이다.
    // 바꾸면 노드의 버전을 올리고 migrate에서 옮긴다.
    StringView key;
    // 화면에 보이는 영어 이름이다. 비어 있으면 key를 보인다.
    StringView displayName;
    AnimationPinType type = AnimationPinType::Float;
    bool input = true;
    // 자주 쓰지 않는 핀이다. 화면이 접어 둔다.
    bool advanced = false;
    AnimationValueSlot defaultValue;
};

constexpr AnimationNodePin AnimationInputPin(StringView key, AnimationPinType type,
                                             AnimationValueSlot defaultValue = {}) noexcept {
    AnimationNodePin pin;
    pin.key = key;
    pin.type = type;
    pin.defaultValue = defaultValue;
    return pin;
}

constexpr AnimationNodePin AnimationOutputPin(StringView key, AnimationPinType type) noexcept {
    AnimationNodePin pin;
    pin.key = key;
    pin.type = type;
    pin.input = false;
    return pin;
}

} // namespace rocks
