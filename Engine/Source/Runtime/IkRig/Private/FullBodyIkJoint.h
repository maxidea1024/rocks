#pragma once

#include <Base/Types.h>
#include <Core/Math/Rotator.h>

namespace rocks {

// 관절의 한 축이다. 범위는 라디안이다.
struct FullBodyIkAxis {
    // 막힌 축이 둘이나 셋일 때만 참이다. 혼자 막힌 축은 범위가 0인 isLimited로 적는다.
    bool isLocked = false;
    bool isLimited = false;
    double minimum = 0.0;
    double maximum = 0.0;
};

// 풀 본 하나에서 캐릭터마다 달라지지 않는 것이다. 본과 그 부모를 잇는 관절의 설정도 갖는다.
struct FullBodyIkJoint {
    // 표의 노드 번호다(FullBodyIkModel.h).
    uint32 node = 0;
    // 부모 막대의 번호다. 맨 위 본은 −1이다. 부모가 늘 앞이다.
    int32 parent = -1;
    // 맨 위까지 거치는 막대의 수다.
    uint32 depth = 0;
    double rotationStiffness = 0.0;
    double positionStiffness = 0.0;
    FullBodyIkAxis x;
    FullBodyIkAxis y;
    FullBodyIkAxis z;
    bool usesPreferredAngles = false;
    Rotator<double> preferredAngles;
};

} // namespace rocks
