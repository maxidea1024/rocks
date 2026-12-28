#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// SolveTwoBoneIk가 받는 것이다. 자리와 길이는 같은 공간의 것이고 유한해야 한다. 거리는 cm다.
struct TwoBoneIkInput {
    Vec3d root;
    Vec3d joint;
    Vec3d end;
    Vec3d goal;
    // 관절이 굽을 쪽이다. root에서 본 방향이고 길이는 상관없다. 0이거나 root에서 goal로 가는 선과
    // 나란하면 joint가 있던 쪽을 쓴다.
    Vec3d bend;
    // joint도 그 선 위에 있을 때 굽을 쪽을 정한다. 보통 root에 있는 본의 회전을 준다.
    Quatd rootRotation;
    // root에서 joint까지와 joint에서 end까지의 길이다. 음수가 아니어야 한다. 지금 자리에서 잰 것이
    // 아니어도 된다.
    double upperLength = 0.0;
    double lowerLength = 0.0;
    // 참이면 목표까지의 거리가 두 길이의 합의 stretchStart배를 넘을 때부터 두 마디를 함께 늘인다.
    // maximumStretch배까지 늘어난다. maximumStretch가 1이나 stretchStart보다 크지 않으면 늘이지
    // 않는다.
    bool allowsStretch = false;
    double stretchStart = 0.75;
    double maximumStretch = 1.25;
};

} // namespace rocks
