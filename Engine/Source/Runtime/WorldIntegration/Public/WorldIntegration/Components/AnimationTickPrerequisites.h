#pragma once

#include <Base/Types.h>
#include <Core/Containers/InlineArray.h>
#include <Core/Containers/Span.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 스켈레탈 메시의 그래프가 이번 프레임의 값을 읽으려면 먼저 Tick해야 하는 컴포넌트의 목록이다
// (IAnimationInputSource::ProvideTickPrerequisites — Docs/Design/AnimationGraph 22.2절). 할당하지
// 않는다.
class AnimationTickPrerequisites {
public:
    static constexpr usize MaxComponents = 8;

    // null과 이미 있는 것은 넣지 않고 참을 준다. 자리가 없으면 거짓이고, 메시는 그 컴포넌트를
    // 기다리지 않는다.
    bool Add(ObjectHandle component) noexcept {
        return component.IsNull() || Contains(component) ||
               components_.TryPushBack(component).IsOk();
    }

    bool Contains(ObjectHandle component) const noexcept {
        for (const ObjectHandle known : components_) {
            if (known == component) {
                return true;
            }
        }

        return false;
    }

    Span<const ObjectHandle> Components() const noexcept {
        return components_.View();
    }

private:
    InlineArray<ObjectHandle, MaxComponents> components_;
};

} // namespace rocks
