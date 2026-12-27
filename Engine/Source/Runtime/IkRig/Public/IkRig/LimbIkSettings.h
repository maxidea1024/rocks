#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <IkRig/IkAxis.h>
#include <IkRig/LimbIkOptions.h>

namespace rocks {

// 팔다리 솔버의 설정이다(Docs/Design/IkRig 3.2절 — UE FIKRigLimbSolverSettings).
struct LimbIkSettings {
    // 사슬의 처음(엉덩이)과 끝(발)이다. 사이에 본이 하나 이상 있어야 한다.
    Name startBone;
    Name endBone;
    Name goal;
    LimbIkOptions options;
    // 발의 앞방향(endForwardAxis)이 목표에서 돈 만큼 다리 전체를 돌린다.
    bool correctsTwist = false;
    IkAxis endForwardAxis = IkAxis::Y;
};

} // namespace rocks
