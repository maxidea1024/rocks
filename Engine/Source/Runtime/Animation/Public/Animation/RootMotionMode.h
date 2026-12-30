#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 애니메이션이 움직인 root를 어떻게 쓸지다(UE ERootMotionMode와 같은 순서 —
// Docs/Design/AnimationComposition 8.3절). 번호는 저장 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class RootMotionMode : uint8 {
    // 뽑지 않는다. root 본의 움직임이 pose에 남는다.
    None = 0,
    // pose에서 빼고 버린다.
    Discard = 1,
    // 단일 클립과 컴포지션에서 뽑아 화면에 보이는 비율로 섞는다. 가중이 시간에 따라 변해서 프레임
    // 길이에 따라 결과가 조금 달라진다.
    Everything = 2,
    // 활성인 컴포지션에서만 뽑고 가중을 곱하지 않는다. 시간을 어떻게 나눠도 결과가 같다.
    AnimationCompositionsOnly = 3
};

} // namespace rocks
