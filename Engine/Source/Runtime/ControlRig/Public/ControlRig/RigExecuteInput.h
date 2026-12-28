#pragma once

#include <Base/Types.h>
#include <Core/Math/Transform.h>

namespace rocks {

// 이벤트를 한 번 실행할 때 밖에서 주는 것이다(Docs/Design/ControlRig 4.1절).
struct RigExecuteInput {
    // 이번 실행이 나아가는 시간(초)이다. 0 이상이고 유한해야 한다.
    double deltaSeconds = 0.0;
    // rig의 원점이 World의 어디인지다. 대개 컴포넌트의 변환이다. 유한하고 회전의 길이가 1이어야
    // 한다.
    Transform3d rigToWorld;
    // 이 실행이 돌 수 있는 명령의 수다. 넘으면 실행을 멈춘다. 잘못 만든 큰 반복이 게임을 멈추지
    // 않게 한다. 이벤트와 반복의 차례마다 그 구간의 길이를 센다.
    uint64 maxInstructions = 1000000;
};

} // namespace rocks
