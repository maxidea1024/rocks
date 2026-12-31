#pragma once

#include <IkRig/TwoBoneIkInput.h>
#include <IkRig/TwoBoneIkResult.h>

namespace rocks {

// 두 마디 팔다리를 식으로 바로 푼다(Docs/Design/ControlRig 13.6절 — UE
// AnimationCore::SolveTwoBoneIK). 자리만 정하고 회전은 부르는 쪽이 정한다. 할당하지 않는다. 두
// 길이가 모두 0이면 거짓이고 result는 그대로다.
//
// 닿지 않는 목표면 end는 목표에 가장 가까운 자리에 머문다. 너무 가까워 접을 수 없을 때도 그렇다.
// UE는 너무 가까우면 end를 목표에 놓아 아래 마디가 늘어난다.
//
// 사용 예(팔꿈치를 pole 쪽으로 굽힌다):
//   TwoBoneIkInput input;
//   input.root = shoulder; input.joint = elbow; input.end = hand; input.goal = target;
//   input.bend = pole - shoulder;
//   input.upperLength = Distance(shoulder, elbow); input.lowerLength = Distance(elbow, hand);
//   TwoBoneIkResult result;
//   if (SolveTwoBoneIk(input, result)) { ... }
ROCKS_IKRIG_API bool SolveTwoBoneIk(const TwoBoneIkInput& input, TwoBoneIkResult& result) noexcept;

} // namespace rocks
