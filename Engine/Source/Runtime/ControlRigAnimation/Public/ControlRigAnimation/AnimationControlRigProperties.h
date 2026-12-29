#pragma once

#include <AnimationGraph/Nodes/AnimationWeightInput.h>
#include <Base/Types.h>
#include <ControlRigAnimation/AnimationRigControlPin.h>
#include <ControlRigAnimation/AnimationRigEventRow.h>
#include <ControlRigAnimation/AnimationRigVariablePin.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/AssetId.h>

namespace rocks {

// Control Rig 노드의 속성이다(Docs/Design/ControlRig 11.7절 — UE FAnimNode_ControlRig).
ROCKS_STRUCT()
struct AnimationControlRigProperties {
    ROCKS_GENERATED_BODY()

    explicit AnimationControlRigProperties(Allocator& allocator) noexcept
        : variables(allocator), controls(allocator), events(allocator), inputBones(allocator),
          outputBones(allocator) {
    }

    // ControlRig 에셋의 id다. 고르지 않으면 컴파일 오류다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Control Rig",
                   AllowedTypes = "rocks::ControlRig")
    AssetId rig{};
    // 0이면 입력 그대로, 1이면 rig의 결과다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig") AnimationWeightInput weight;
    // 핀으로 줄 변수다. 핀을 두면 값은 늘 핀이 정한다. 상한은 MaxControlRigPins다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Variable Pins", MaxElements = 40)
    Array<AnimationRigVariablePin> variables;
    // 핀으로 줄 컨트롤이다. 상한은 MaxControlRigPins다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Control Pins", MaxElements = 40)
    Array<AnimationRigControlPin> controls;
    // 차례로 실행할 이벤트다. 비면 Forward 하나다. 상한은 MaxControlRigEvents다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", MaxElements = 8)
    Array<AnimationRigEventRow> events;
    // 거짓이면 입력 자세를 rig에 넣지 않는다. 본은 rig의 자세에서 시작한다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Transfer Pose")
    bool transfersPose = true;
    // 거짓이면 입력 커브를 rig에 넣지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Transfer Curves")
    bool transfersCurves = true;
    // 평가마다 본을 처음 자세로 되돌린 뒤 입력을 넣는다. 거짓이면 넣지 않은 본은 앞의 결과에서
    // 이어진다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Reset To Initial")
    bool resetsToInitial = true;
    // rig에 넣을 본이다. 비면 모두다.
    ROCKS_PROPERTY(Edit, Category = "Input", DisplayName = "Input Bones", MaxElements = 1024)
    Array<Name> inputBones;
    // rig에서 꺼낼 본이다. 비면 모두다.
    ROCKS_PROPERTY(Edit, Category = "Output", DisplayName = "Output Bones", MaxElements = 1024)
    Array<Name> outputBones;
    // 참이면 rig를 만들 때 메시와 이름이 같은 본의 처음 자세를 메시의 기준 자세로 바꾼다. rig를
    // 만든 스켈레톤과 몸의 비율이 다른 메시에 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Use Mesh Reference Pose")
    bool usesMeshReferencePose = false;
    // 이 번호보다 먼 LOD에서는 실행하지 않는다. −1이면 늘 실행한다.
    ROCKS_PROPERTY(Edit, Category = "Control Rig", DisplayName = "Max LOD", Min = -1)
    int32 maxLod = -1;
};

} // namespace rocks
