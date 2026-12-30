#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 자세에 든 root의 움직임(뿌리 본의 변환 속성 RootMotionDelta)으로 Actor를 옮길지다(UE
// EAttributeBasedRootMotionMode — Docs/Design/MotionWarping 4.6절). 번호는 저장 값이라 바꾸지
// 않는다.
ROCKS_ENUM()
enum class AttributeRootMotion : uint8 {
    // 쓰지 않는다.
    Off = 0,
    // 자세가 적은 이동량을 그대로 쓴다. 옮긴 양의 합이 적은 양과 같다. 자세를 건너뛰는 메시에서는
    // 움직임이 끊겨 보인다.
    Delta = 1,
    // 이동량을 속도로 바꿔 흐른 시간만큼 쓴다. 자세를 건너뛰거나 프레임 길이가 달라져도 매끄럽다.
    Velocity = 2
};

} // namespace rocks
