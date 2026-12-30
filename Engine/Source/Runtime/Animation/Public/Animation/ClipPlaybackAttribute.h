#pragma once

#include <Animation/AnimationAttributeType.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>

namespace rocks {

// 재생할 클립의 애니메이션 속성 하나다(Docs/Design/AnimationRuntime 10.2절). 규칙은
// ClipAttributeTrack과 같고 글만 다르다. 평가할 때 글을 복사하지 않도록 공유한다.
//
// 수명: 글은 이 값이 사라진 뒤에도 pose에 남을 수 있으므로 할당기는 그보다 오래 살아야 한다.
// 스레드: 만든 뒤에는 여러 스레드가 동시에 읽어도 된다.
struct ClipPlaybackAttribute {
    explicit ClipPlaybackAttribute(Allocator& allocator) noexcept
        : times(allocator), numbers(allocator), integers(allocator), texts(allocator) {
    }

    Name bone;
    Name name;
    AnimationAttributeType type = AnimationAttributeType::Float;
    Array<float> times;
    Array<float> numbers;
    Array<int32> integers;
    // 빈 글은 nullptr이다.
    Array<SharedPtr<const String>> texts;
};

} // namespace rocks
