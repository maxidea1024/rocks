#pragma once

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodePropertyReader.h>
#include <PoseRetarget/RetargetGameValueKind.h>
#include <PoseRetargetAnimation/RetargetSourceMode.h>

// Pose Retarget 노드의 속성과 핀이다(Docs/Design/PoseRetarget 5.3절). 값 핀의 차례는 Grounded,
// 그다음 게임 값이다. DescribePoseRetargetPins가 만들고 노드가 같은 차례로 읽는다.
namespace rocks {

// 게임 값 하나의 핀이다(AnimationRetargetValuePin).
struct RetargetValuePinSettings {
    Name name;
    RetargetGameValueKind kind = RetargetGameValueKind::Number;
};

struct PoseRetargetNodeSettings {
    // AnimationGraphData::nodeAssets의 번호다.
    uint32 retarget = 0;
    RetargetSourceMode sourceMode = RetargetSourceMode::ParentMesh;
    bool groundedPin = false;
    int32 maxLod = animation_nodes::EveryLod;
    int32 ikMaxLod = animation_nodes::EveryLod;
    Span<const RetargetValuePinSettings> values;

    bool TakesInputPose() const noexcept {
        return sourceMode == RetargetSourceMode::InputPose;
    }
};

// 오류: 에셋을 고르지 않음 NotFound, 이름이 비었거나 겹친 게임 값, 상한을 넘은 수, 범위 밖의 값
// InvalidArgument, 할당 실패.
Result<void> ReadPoseRetargetNodeSettings(AnimationSettingsReader& reader,
                                          PoseRetargetNodeSettings& out) noexcept;

// 이름이 비었거나 앞과 겹친 줄은 핀을 내지 않는다. 이름을 적는 동안에도 다른 핀이 남는다. 그런
// 줄이 있으면 컴파일이 실패한다(ReadPoseRetargetNodeSettings).
Result<void> DescribePoseRetargetPins(nodegraph::NodePropertyReader& properties,
                                      AnimationNodePinList& pins) noexcept;

} // namespace rocks
