#pragma once

#include "FullBodyIkJoint.h"
#include "FullBodyIkTarget.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <IkRig/FullBodyIkBone.h>
#include <IkRig/FullBodyIkSettings.h>
#include <IkRig/FullBodyIkTuning.h>

namespace rocks {

// 전신 풀이에서 pose와 상관없는 표다(Docs/Design/IkRig 4.2절). 노드는 풀고 나서 놓을 본이고, 자식이
// 있는 노드와 맨 위 노드만 막대를 갖는다. 자식이 없는 목표의 본은 부모의 막대가 끈다.
struct FullBodyIkModel {
    // 막대의 차례다. 노드의 차례와 같고 0번이 맨 위다.
    Span<const FullBodyIkJoint> joints;
    // 맨 위를 뺀 막대를 끝에서 뿌리로 늘어놓은 것이다. 관절을 이 차례로 푼다.
    Span<const uint32> order;
    Span<const FullBodyIkTarget> targets;
    // 노드마다 막대의 번호다. 막대가 없으면 −1이다.
    Span<const int32> bodyOf;
};

// parents(노드마다 부모 노드, 0번은 −1)와 targets의 node로 표를 채우고 막대의 수를 준다. 막대는
// joints의 앞에서부터, 차례는 order의 앞에서부터(막대의 수보다 하나 적다) 적는다. 배열은 노드의
// 수보다 짧지 않다. 할당하지 않는다.
usize BuildFullBodyModel(Span<const int32> parents, Span<FullBodyIkTarget> targets,
                         Span<FullBodyIkJoint> joints, Span<uint32> order,
                         Span<int32> bodyOf) noexcept;

// 설정을 범위로 자르고 푸는 단위로 바꿔 넣는다. 유한해야 한다.
void ReadJointSettings(const FullBodyIkBone& settings, FullBodyIkJoint& joint) noexcept;
void ReadTargetSettings(const FullBodyIkGoal& settings, FullBodyIkTarget& target) noexcept;

// 설정에서 목록을 뺀 것이다.
FullBodyIkTuning TuningOf(const FullBodyIkSettings& settings) noexcept;
// 범위로 자른 것이다. 유한해야 한다.
FullBodyIkTuning ClampTuning(const FullBodyIkTuning& tuning) noexcept;

} // namespace rocks
