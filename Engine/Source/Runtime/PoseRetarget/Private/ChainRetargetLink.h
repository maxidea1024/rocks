#pragma once

#include <Base/Types.h>
#include <Core/Math/Quaternion.h>
#include <Core/Math/Transform.h>
#include <PoseRetarget/RetargetChainPoint.h>

namespace rocks {

// 대상 사슬의 본 하나가 원본에서 볼 곳과, 연결할 때 구해 둔 값이다.
struct ChainRetargetLink {
    // 거짓이면 부모를 따라간다.
    bool followsSource = true;
    // 회전과 자리를 볼 곳이다.
    RetargetChainPoint point;
    // 원본에서 본 회전에 곱하면 대상의 회전이 된다.
    Quatd toTarget = Quatd::Identity();
    // 리타깃 pose의 local 변환이다.
    Transform3d rest = Transform3d::Identity();

    // StretchNonUniformly: 늘어난 정도를 잴 원본 뼈의 끝과 그 길이(리타깃 pose)다. 끝이 0이면
    // 늘이지 않는다.
    uint32 stretchLink = 0;
    double stretchReference = 0.0;
    // OrientAndScale: 방향을 볼 원본 뼈의 끝과, 원본 뼈의 방향을 대상 뼈의 방향으로 돌리는 회전과,
    // 두 뼈의 길이다(리타깃 pose).
    uint32 orientLink = 0;
    Quatd orient = Quatd::Identity();
    // 그 원본 뼈의 부모의 회전이다(리타깃 pose).
    Quatd orientParent = Quatd::Identity();
    double sourceLength = 0.0;
    double targetLength = 0.0;
};

} // namespace rocks
