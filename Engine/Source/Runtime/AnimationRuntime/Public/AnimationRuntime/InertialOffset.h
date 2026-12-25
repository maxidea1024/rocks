#pragma once

#include <Base/Types.h>

namespace rocks {

// 관성 블렌드가 줄이는 값 하나의 지금 크기다(Docs/Design/AnimationComposition 7.4절, UE
// AnimNode_Inertialization CalcInertialFloat). offset에서 시작해 duration에 0이 되는 5차 다항식이고
// 끝에서 속도와 가속도도 0이다.
//
// 인자: offset은 처음 크기, speed는 처음의 초당 변화다. 0에서 멀어지는 속도는 0으로 본다. 0을
// 지나칠 만큼 빠르게 줄고 있었으면 지나치지 않게 더 일찍 끝낸다. time은 시작한 뒤 지난 시간,
// duration은 끝나는 시간(초)이다. time이 duration 이상이거나 유한하지 않은 입력이면 0이다.
//
// 사용 예:
//   const float left = EvaluateInertialOffset(diff.angle, diff.angleSpeed, elapsed, 0.2f);
ROCKS_ANIMATIONRUNTIME_API float EvaluateInertialOffset(float offset, float speed, float time,
                                                        float duration) noexcept;

} // namespace rocks
