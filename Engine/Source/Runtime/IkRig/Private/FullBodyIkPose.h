#pragma once

#include "FullBodyIkModel.h"
#include "FullBodyIkState.h"

#include <IkRig/FullBodyIkTuning.h>

namespace rocks {

// 노드의 자리와 회전을 읽어 막대로 풀고 다시 노드에 적는다(Docs/Design/IkRig 4.2, 4.3절). 솔버와
// SolveFullBodyIk가 함께 쓴다. state의 positions와 rotations에 지금 자세를, pins의 isActive,
// target, targetRotation에 목표를 채워 부른다. tuning은 범위로 자른 것이다. 모든 목표가 이미
// 제자리면 거짓이고 아무것도 바꾸지 않는다. 할당하지 않는다.
bool SolveFullBodyPose(const FullBodyIkTuning& tuning, const FullBodyIkModel& model,
                       const FullBodyIkState& state) noexcept;

} // namespace rocks
