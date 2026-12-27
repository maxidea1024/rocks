#pragma once

#include <Core/Containers/Span.h>
#include <Core/TypeKey.h>
#include <IkRig/IkGoal.h>

namespace rocks {

namespace detail {
class IkGoalRecorder;
} // namespace detail

// 게임이 IK Rig 노드에 주는 목표다(AnimationNodeInputs — Docs/Design/IkRig 5.2절). 이름이 같은
// 핀의 목표를 통째로 이긴다. rig에 없는 이름은 쓰지 않는다.
//
// goals는 평가가 끝날 때까지 살아 있어야 한다.
struct IkGoalInput {
    Span<const IkGoal> goals;
    // 디버그 표시를 켠 IkRigComponent가 준다. 다른 곳은 비워 둔다.
    detail::IkGoalRecorder* recorder = nullptr;
};

} // namespace rocks

ROCKS_DECLARE_NATIVE_TYPE_KEY(rocks::IkGoalInput, ROCKS_IKRIGANIMATION_API)
