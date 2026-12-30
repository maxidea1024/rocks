#pragma once

#include <ControlRig/RigSettingsReader.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/FullBodyIkBone.h>
#include <IkRig/FullBodyIkGoal.h>
#include <IkRig/FullBodyIkTuning.h>

namespace rocks::rig_nodes {

// Full Body IK 노드의 속성(RigFullBodyIkProperties)을 실행용으로 바꾼 것이다. 배열은 프로그램의
// 것이다.
struct FullBodyRigSettings {
    FullBodyIkTuning tuning;
    // goal은 본의 이름이다.
    Span<const FullBodyIkGoal> goals;
    Span<const FullBodyIkBone> bones;
    Span<const Name> excluded;
};

Result<void> ReadFullBodySettings(RigSettingsReader& reader, FullBodyRigSettings& out) noexcept;

} // namespace rocks::rig_nodes
