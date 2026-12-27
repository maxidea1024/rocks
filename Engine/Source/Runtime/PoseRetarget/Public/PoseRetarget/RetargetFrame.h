#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Transform.h>
#include <IkRig/IkPose.h>
#include <PoseRetarget/RetargetPelvisMotion.h>

namespace rocks {

// step 하나가 한 프레임에서 보고 고치는 것이다(Docs/Design/PoseRetarget 2.4절).
struct RetargetFrame {
    // 원본의 본마다의 component 변환이다. 모든 본이 있고 크기는 1이다.
    Span<const Transform3d> source;
    // 대상의 pose다. 앞 step들의 결과다.
    IkPose& target;
    RetargetPelvisMotion pelvis = {};
    // 앞 프레임에서 지난 시간이다(초). 0이면 기억을 바꾸지 않는다.
    double deltaSeconds = 0.0;
};

} // namespace rocks
