#pragma once

#include <Object/ObjectHandle.h>

namespace rocks {

// 포인터 하나가 지금 가리키는 컴포넌트와 그 Actor다. 가리키는 것이 없으면 둘 다 null이다.
// 컴포넌트가 먼저 파괴돼도 Actor에 나감을 알릴 수 있도록 둘을 함께 기억한다.
struct PointerTarget {
    ObjectHandle component;
    ObjectHandle actor;

    bool IsNull() const noexcept {
        return component.IsNull() && actor.IsNull();
    }

    friend bool operator==(const PointerTarget&, const PointerTarget&) noexcept = default;
};

} // namespace rocks
