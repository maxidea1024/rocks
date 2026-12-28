#pragma once

#include <AnimationGraph/AnimationNodePinList.h>
#include <AnimationGraph/AnimationSettingsReader.h>
#include <AnimationGraph/Nodes/AnimationNodeLod.h>
#include <AnimationGraph/Nodes/AnimationNodeWeight.h>
#include <Base/Types.h>
#include <ControlRig/RigControlType.h>
#include <ControlRig/RigEvent.h>
#include <ControlRigAnimation/AnimationRigVariableType.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/NodePropertyReader.h>

// Control Rig 노드의 속성과 핀이다(Docs/Design/ControlRig 11.7절). 핀의 차례는 가중, 변수마다의
// 핀, 컨트롤마다의 핀이다. 변환은 이동, 회전, 크기의 셋이고 나머지는 하나다.
// DescribeControlRigPins가 만들고 노드가 같은 차례로 읽는다.
namespace rocks {

// 변수 하나의 핀이다(AnimationRigVariablePin).
struct RigVariablePinSettings {
    Name name;
    AnimationRigVariableType type = AnimationRigVariableType::Float;
    bool rebuildsRig = false;
    // 첫 핀의 번호다. 가중 다음의 핀을 0으로 센다.
    uint32 firstPin = 0;
};

// 컨트롤 하나의 핀이다(AnimationRigControlPin).
struct RigControlPinSettings {
    Name name;
    RigControlType type = RigControlType::Transform;
    uint32 firstPin = 0;
};

struct RigEventSettings {
    RigEvent event = RigEvent::Forward;
    Name name;
    // 목록의 앞에 같은 이벤트가 있다. 시간이 두 번 가지 않게 한다.
    bool isRepeated = false;
};

constexpr uint32 RigPinCountOf(AnimationRigVariableType type) noexcept {
    return type == AnimationRigVariableType::Transform ? 3 : 1;
}

constexpr uint32 RigPinCountOf(RigControlType type) noexcept {
    return type == RigControlType::Transform ? 3 : 1;
}

struct ControlRigNodeSettings {
    // AnimationGraphData::nodeAssets의 번호다.
    uint32 rig = 0;
    animation_nodes::WeightSettings weight;
    Span<const RigVariablePinSettings> variables;
    Span<const RigControlPinSettings> controls;
    // 적어도 하나다.
    Span<const RigEventSettings> events;
    Span<const Name> inputBones;
    Span<const Name> outputBones;
    // 가중을 뺀 핀의 수다.
    uint32 pinCount = 0;
    int32 maxLod = animation_nodes::EveryLod;
    bool transfersPose = true;
    bool transfersCurves = true;
    bool resetsToInitial = true;
    bool usesMeshReferencePose = false;

    // 변수의 첫 핀의 번호다(값 핀만 센 번호). 가중이 커브면 가중의 핀이 없다.
    uint32 FirstInput() const noexcept {
        return weight.input.source == AnimationWeightSource::Curve ? 0 : 1;
    }
};

// 오류: rig를 고르지 않음 NotFound, 이름이 비었거나 겹친 줄, 이름이 없는 Named 이벤트, 상한을 넘은
// 수, 유한하지 않은 값 InvalidArgument, 할당 실패.
Result<void> ReadControlRigNodeSettings(AnimationSettingsReader& reader,
                                        ControlRigNodeSettings& out) noexcept;

// 이름이 비었거나 앞과 겹친 줄은 핀을 내지 않는다. 이름을 적는 동안에도 다른 핀이 남는다. 그런
// 줄이 있으면 컴파일이 실패한다(ReadControlRigNodeSettings).
Result<void> DescribeControlRigPins(nodegraph::NodePropertyReader& properties,
                                    AnimationNodePinList& pins) noexcept;

} // namespace rocks
