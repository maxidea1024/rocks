#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <IkRig/IkAxis.h>
#include <IkRig/LimbIkOptions.h>
#include <Meta/Annotations.h>

namespace rocks {

// 팔다리 솔버의 설정이다(Docs/Design/IkRig 3.2절 — UE FIKRigLimbSolverSettings).
ROCKS_STRUCT()
struct LimbIkSettings {
    ROCKS_GENERATED_BODY()

    // 사슬의 처음(엉덩이)과 끝(발)이다. 사이에 본이 하나 이상 있어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Limb") Name startBone;
    ROCKS_PROPERTY(Edit, Category = "Limb") Name endBone;
    ROCKS_PROPERTY(Edit, Category = "Limb") Name goal;
    ROCKS_PROPERTY(Edit, Category = "Limb") LimbIkOptions options;
    // 발의 앞방향(endForwardAxis)이 목표에서 돈 만큼 다리 전체를 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Limb") bool correctsTwist = false;
    ROCKS_PROPERTY(Edit, Category = "Limb", EnableIf = "correctsTwist")
    IkAxis endForwardAxis = IkAxis::Y;
};

} // namespace rocks
