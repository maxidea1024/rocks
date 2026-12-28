#pragma once

#include <Core/Math/Vector3.h>

namespace rocks {

// SolveTwoBoneIk가 준 것이다.
struct TwoBoneIkResult {
    Vec3d joint;
    Vec3d end;
    // root에서 end로 가는 방향이다(단위). 둘이 겹쳐 있어도 있다.
    Vec3d direction;
    // 굽은 쪽의 방향이다(단위, direction에 수직). 다 펴진 팔에도 있다. 본의 둘째 축을 이
    // 쪽으로 굴린다.
    Vec3d bend;
    // 받은 joint가 root와 goal을 잇는 선 위에 있었다. bend는 준 방향이나 본의 회전으로 정한 것이다.
    bool isStraight = false;
};

} // namespace rocks
