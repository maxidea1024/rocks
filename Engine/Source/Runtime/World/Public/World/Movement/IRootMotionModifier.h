#pragma once

#include <Core/Math/Transform.h>
#include <Meta/Annotations.h>
#include <World/Movement/RootMotionModifierContext.h>

namespace rocks {

// 애니메이션이 준 움직임을 Actor에 쓰기 전에 고치는 컴포넌트다(Docs/Design/MotionWarping 4.1절 — UE
// UCharacterMovementComponent::ProcessRootMotionPreConvertToWorld). 목표에 닿게 움직임을 바꾸는
// 기능이 구현하고, Actor를 옮기는 쪽은 그 기능을 몰라도 된다. Actor의 컴포넌트 목록에서 가장 앞에
// 있는 것 하나만 쓴다. 꺼진(SetEnabled(false)) 컴포넌트와 아직 등록되지 않은 컴포넌트는 건너뛴다.
//
// 사용 예(움직임을 절반으로 줄이는 컴포넌트):
//   Transform3f HalfMotion::ModifyRootMotion(const RootMotionModifierContext& context,
//                                            const Transform3f& motion) noexcept {
//       Transform3f half = motion;
//       half.translation = motion.translation * static_cast<float>(0.5 * context.translationScale);
//       return half;
//   }
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_INTERFACE(NativeOnly)
class ROCKS_WORLD_API IRootMotionModifier {
    ROCKS_GENERATED_BODY()

public:
    // motion은 context.provider가 이번에 준 component 공간의 움직임이다. 같은 공간의 고친 움직임을
    // 돌려준다. context.translationScale을 곱하는 것도 이 함수의 일이다. 움직임을 쓰지 않는
    // 프레임(재생이 없거나, 이동이 멈춰 있거나, 서버가 옮기는 Actor)에는 부르지 않는다. 안에서
    // 게임의 처리기를 불러도 된다. 부른 쪽은 돌아온 뒤에 Actor와 컴포넌트가 남아 있는지 다시 본다.
    //
    // 계약(ROCKS_ASSERT): 돌려주는 값은 유한하고 회전은 단위 쿼터니언이다.
    virtual Transform3f ModifyRootMotion(const RootMotionModifierContext& context,
                                         const Transform3f& motion) noexcept = 0;

protected:
    ~IRootMotionModifier() = default;
};

} // namespace rocks
