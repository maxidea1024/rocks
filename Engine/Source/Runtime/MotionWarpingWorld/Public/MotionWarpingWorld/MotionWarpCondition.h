#pragma once

#include <Meta/Annotations.h>
#include <MotionWarping/MotionWarpComparison.h>
#include <MotionWarping/MotionWarpMeasure.h>
#include <Object/ObjectRefs.h>
#include <World/SceneComponent.h>

namespace rocks {

// 목표의 규칙에 든 조건 하나다(Docs/Design/MotionWarping 2.4절 — UE
// UMotionWarpingSwitchOffCondition). Actor의 자리에서 목표나 다른 컴포넌트까지를 재어 value와
// 견준다. MotionWarpingComponent::AddTargetRule에 준다.
//
// 사용 예(Sparks — 상대가 3m 넘게 달아나면 그 자리까지만 간다):
//   warping.RemoveTargetRules("Opponent");
//   let far = MotionWarpCondition(Value: 300.0, MeasuresComponent: true, TargetComponent:
//   opponent); _ = warping.AddTargetRule("Opponent", MotionWarpRuleEffect.StopFollowing, [far]);
ROCKS_STRUCT(ScriptType)
struct MotionWarpCondition {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Transient, ScriptWritable)
    MotionWarpMeasure measure = MotionWarpMeasure::Distance;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    MotionWarpComparison comparison = MotionWarpComparison::Greater;
    // cm 또는 도다.
    ROCKS_PROPERTY(Transient, ScriptWritable) double value = 0.0;
    // 맞은 뒤에는 이만큼 더 되돌아가야 풀린다. 문턱에서 떨리지 않게 멈춤 효과에 준다.
    ROCKS_PROPERTY(Transient, ScriptWritable) double margin = 0.0;
    // 참이면 목표 대신 component의 자리를 잰다. 목표의 자리는 떨어진 위치를 더한 것이라, 상대와의
    // 거리를 재려면 상대의 컴포넌트를 준다. 컴포넌트가 사라지면 맞지 않은 것이다.
    ROCKS_PROPERTY(Transient, ScriptWritable) bool measuresComponent = false;
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "TargetComponent")
    WeakObjectRef<SceneComponent> component;
};

} // namespace rocks
