#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션 속성 값의 타입이다(Docs/Design/AnimationRuntime 10.1절). 번호는 저장 값이라 바꾸지
// 않는다.
ROCKS_ENUM()
enum class AnimationAttributeType : uint8 {
    // 실수다. 없으면 0이다.
    Float = 0,
    // 정수다. 키 사이에서는 앞 키의 값이고, 섞으면 끝에 한 번 반올림한다.
    Int = 1,
    // 이동이나 방향이다. 정규화하지 않는다.
    Vector = 2,
    // 회전이다. 없으면 단위 회전이다.
    Quaternion = 3,
    // 이동, 회전, 크기다. 없으면 단위 변환이다.
    Transform = 4,
    // 글이다. 섞지 않고 하나를 고른다.
    Text = 5
};

// AnimationAttributeType 값의 수다.
inline constexpr uint32 AnimationAttributeTypeCount = 6;

} // namespace rocks
