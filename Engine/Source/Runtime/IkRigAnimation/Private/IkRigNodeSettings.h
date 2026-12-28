#pragma once

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <AnimationGraph/Nodes/AnimationNodeWeight.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <IkRig/IkGoalSpace.h>
#include <NodeGraph/NodePropertyReader.h>

// IK Rig 노드의 속성과 핀이다(Docs/Design/IkRig 5.2절). 핀의 차례는 가중, 그다음 목표마다 위치,
// 위치 비율, 회전, 회전 비율이다. DescribeIkRigPins가 만들고 노드가 같은 차례로 읽는다.
namespace rocks {

// 목표 하나의 핀이다(AnimationIkGoalPins).
struct IkGoalPinSettings {
    Name name;
    bool position = true;
    bool positionAlpha = false;
    bool rotation = false;
    bool rotationAlpha = false;
    IkGoalSpace positionSpace = IkGoalSpace::Component;
    IkGoalSpace rotationSpace = IkGoalSpace::Component;
};

struct IkRigNodeSettings {
    // AnimationGraphData::nodeAssets의 번호다.
    uint32 rig = 0;
    animation_nodes::WeightSettings weight;
    int32 maxLod = animation_nodes::EveryLod;
    bool startsFromReferencePose = false;
    Span<const IkGoalPinSettings> goals;

    // 목표의 첫 핀의 번호다(값 핀만 센 번호). 가중이 커브면 가중의 핀이 없다.
    uint32 FirstGoalInput() const noexcept {
        return weight.input.source == AnimationWeightSource::Curve ? 0 : 1;
    }
};

// 오류: rig를 고르지 않음 NotFound, 이름이 비었거나 겹친 목표, 상한을 넘은 수, 유한하지 않은 값
// InvalidArgument, 할당 실패.
Result<void> ReadIkRigNodeSettings(AnimationSettingsReader& reader,
                                   IkRigNodeSettings& out) noexcept;

// 이름이 비었거나 앞과 겹친 줄은 핀을 내지 않는다. 이름을 적는 동안에도 다른 핀이 남는다. 그런
// 줄이 있으면 컴파일이 실패한다(ReadIkRigNodeSettings).
Result<void> DescribeIkRigPins(nodegraph::NodePropertyReader& properties,
                               AnimationNodePinList& pins) noexcept;

} // namespace rocks
